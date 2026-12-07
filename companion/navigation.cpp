#include "navigation.h"

#include <algorithm>

namespace san14 {
namespace {

constexpr uint64_t MinReleaseMs = 140; // measured acknowledgement is also required
constexpr uint64_t MinReleaseTicks = 5; // four pressed ticks and a released tick
constexpr uint64_t StepTimeoutMs = 700;
constexpr uint64_t RequestTimeoutMs = 6000;

bool OpensDialog(Command target, const GameState& game) {
    return target.category >= 0 && target.category < CategoryCount &&
           target.item >= 0 && target.item < CommandSlots &&
           game.entries[target.category][target.item] == Entry::OpensDialog;
}

bool CanNavigateTo(Command target, const GameState& game) {
    if (target.category < 0 || target.category >= CategoryCount ||
        target.item < 0 || target.item >= CommandSlots) {
        return false;
    }
    const auto entry = game.entries[target.category][target.item];
    return entry == Entry::OpensDialog || entry == Entry::CheckInGame;
}

bool CanStart(Command target, const GameState& game) {
    switch (game.screen) {
    case Screen::Map:
    case Screen::Categories:
        return true;
    case Screen::Commands:
        return game.category == target.category || game.back_to_categories;
    case Screen::Dialog:
        return game.dialog && *game.dialog != target && game.back_to_categories &&
               (game.dialog_has_no_changes || game.dialog_uses_native_back);
    default:
        return false;
    }
}

} // namespace

bool Navigation::Request(Command target, const GameState& game, uint64_t now_ms) {
    if (target_ || !game.sample || !CanNavigateTo(target, game) || !CanStart(target, game)) {
        return false;
    }
    target_ = target;
    previous_ = Locate(game);
    player_input_epoch_ = game.player_input_epoch;
    request_ms_ = now_ms;
    request_sample_ = game.sample;
    return true;
}

void Navigation::Cancel() {
    target_.reset();
    expected_.reset();
    returning_from_dialog_ = false;
}

Navigation::Location Navigation::Locate(const GameState& game) {
    switch (game.screen) {
    case Screen::Categories:
        return {game.screen, game.menu.focus, -1, std::nullopt};
    case Screen::Commands:
        return {game.screen, game.menu.focus, game.category, std::nullopt};
    case Screen::Dialog:
        return {game.screen, -1, -1, game.dialog};
    default:
        return {game.screen, -1, -1, std::nullopt};
    }
}

Button Navigation::Press(Button button, Location destination, const GameState& game, uint64_t now_ms) {
    expected_ = destination;
    previous_ = Locate(game);
    press_ms_ = now_ms;
    press_sample_ = game.sample;
    acknowledged_ = false;
    returning_from_dialog_ = button == Button::B && game.screen == Screen::Dialog;
    return button;
}

Button Navigation::MoveTo(int item, const GameState& game, uint64_t now_ms) {
    const auto order = game.menu.order;
    const auto current = std::ranges::find(order, game.menu.focus);
    const auto target = std::ranges::find(order, item);
    if (current == order.end() || target == order.end()) {
        Cancel();
        return Button::None;
    }
    const auto count = static_cast<std::ptrdiff_t>(order.size());
    const auto diff = target - current;
    const auto forward = (diff + count) % count;
    const bool down = game.menu.wraps ? forward <= count - forward : diff > 0;
    auto next = Locate(game);
    const auto index = current - order.begin();
    next.focus = order[(index + (down ? 1 : count - 1)) % count];
    return Press(down ? Button::Down : Button::Up, next, game, now_ms);
}

Button Navigation::Update(const GameState& game, uint64_t now_ms) {
    if (!target_) {
        return Button::None;
    }
    const auto target = *target_;
    if (!game.sample || game.player_input_epoch != player_input_epoch_ ||
        now_ms - request_ms_ >= RequestTimeoutMs || game.screen == Screen::Unknown) {
        Cancel();
        return Button::None;
    }
    if (expected_ && now_ms - press_ms_ >=
        (returning_from_dialog_ || expected_->screen == Screen::Dialog ? NativeDialogTimeoutMs : StepTimeoutMs)) {
        Cancel();
        return Button::None;
    }
    if (game.screen == Screen::Transition) {
        return Button::None;
    }
    if (!expected_ && game.sample <= request_sample_) {
        return Button::None;
    }
    if (!CanNavigateTo(target, game)) {
        Cancel();
        return Button::None;
    }

    const auto here = Locate(game);
    const bool released = !press_sample_ ||
                          (game.sample > press_sample_ &&
                           game.sample - press_sample_ >= MinReleaseTicks &&
                           now_ms - press_ms_ >= MinReleaseMs);
    if (expected_) {
        if (game.sample <= press_sample_ || (!acknowledged_ && here == previous_)) {
            return Button::None;
        }
        if (!acknowledged_ && returning_from_dialog_ && here.screen == Screen::Map) {
            expected_ = here;
        } else if (!acknowledged_ && expected_->focus == -1) {
            expected_->focus = here.focus; // original screen picks its own initial focus
        }
        if (here != *expected_) {
            Cancel();
            return Button::None;
        }
        acknowledged_ = true;
        if (here.screen == Screen::Dialog) {
            Cancel();
            return Button::None;
        }
        if (!released) {
            return Button::None;
        }
        expected_.reset();
    } else if (here != previous_) {
        Cancel();
        return Button::None;
    }
    if (!released) {
        return Button::None;
    }

    const Location categories{Screen::Categories, -1, -1, std::nullopt};
    switch (game.screen) {
    case Screen::Map:
        return Press(Button::Y, categories, game, now_ms);
    case Screen::Categories:
        if (game.menu.focus != target.category) {
            return MoveTo(target.category, game, now_ms);
        }
        if (std::ranges::find(game.menu.order, target.category) != game.menu.order.end()) {
            return Press(Button::A, {Screen::Commands, -1, target.category, std::nullopt}, game, now_ms);
        }
        break;
    case Screen::Commands:
        if (game.category != target.category) {
            if (game.back_to_categories) {
                return Press(Button::B, categories, game, now_ms);
            }
        } else if (game.menu.focus != target.item) {
            return MoveTo(target.item, game, now_ms);
        } else if (OpensDialog(target, game) &&
                   std::ranges::find(game.menu.order, target.item) != game.menu.order.end()) {
            return Press(Button::A, {Screen::Dialog, -1, -1, target}, game, now_ms);
        }
        break;
    case Screen::Dialog:
        if (CanStart(target, game)) {
            return Press(Button::B, categories, game, now_ms);
        }
        break;
    default:
        break;
    }
    Cancel();
    return Button::None;
}

} // namespace san14
