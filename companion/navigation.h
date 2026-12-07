#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace san14 {

enum class Screen { Unknown, Transition, Map, Categories, Commands, Dialog };
enum class Button { None, Y, Up, Down, A, B, Information };
enum class Entry { Unread, Hidden, Disabled, CheckInGame, OpensDialog };

constexpr int CategoryCount = 7;
constexpr int CommandSlots = 12;
constexpr uint64_t NativeDialogTimeoutMs = 1500; // native window animations can outlast a menu step

struct Command {
    int category;
    int item;
    bool operator==(const Command&) const = default;
};

// This is focus order, including any unavailable entry the original game still lets the
// cursor reach. An adapter must supply the real order, with any unfocusable entries omitted.
struct Menu {
    std::span<const int> order;
    int focus = -1;
    bool wraps = false;
};

using CommandEntries = std::array<std::array<Entry, CommandSlots>, CategoryCount>;

struct FactionTotals {
    uint64_t gold = 0;
    uint64_t food = 0;
    uint64_t troops = 0;
    uint64_t officers = 0;
};

struct GameState {
    Screen screen = Screen::Unknown;
    uint64_t sample = 0;              // increases once per host sampling tick
    uint64_t player_input_epoch = 0;  // changes on physical input, excludes virtual presses
    Menu menu;
    int category = -1;                // category owning the open submenu
    std::optional<Command> dialog;    // identity read from the game
    bool back_to_categories = false;
    bool dialog_has_no_changes = false;
    bool dialog_uses_native_back = false;
    int year = -1;
    int month = -1;
    int ten_day = -1;
    int orders = -1;
    std::optional<FactionTotals> faction;
    CommandEntries entries{};
};

class Navigation {
public:
    bool Request(Command target, const GameState& game, uint64_t now_ms);
    Button Update(const GameState& game, uint64_t now_ms);
    void Cancel();
    bool Pending() const { return target_.has_value(); }

private:
    struct Location {
        Screen screen;
        int focus = -1;
        int category = -1;
        std::optional<Command> dialog;
        bool operator==(const Location&) const = default;
    };

    static Location Locate(const GameState& game);
    Button Press(Button button, Location destination, const GameState& game, uint64_t now_ms);
    Button MoveTo(int item, const GameState& game, uint64_t now_ms);

    std::optional<Command> target_;
    std::optional<Location> expected_;
    Location previous_{Screen::Unknown, -1, -1, std::nullopt};
    uint64_t player_input_epoch_ = 0;
    uint64_t request_ms_ = 0;
    uint64_t request_sample_ = 0;
    uint64_t press_ms_ = 0;
    uint64_t press_sample_ = 0;
    bool acknowledged_ = false;
    bool returning_from_dialog_ = false;
};

} // namespace san14
