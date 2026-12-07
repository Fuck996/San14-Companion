#include "dsmod_module_extensions.h"
#include "live_state.h"
#include "navigation.h"
#include "system_hud.h"

#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <new>
#include <string_view>
#include <utility>

namespace {

using namespace san14;

constexpr uint64_t TitleId = 0x0100CD4012DCA000;
constexpr char San14Build[] = "33E595CFF4FCB98133AEC71353632F036ACBB557000000000000000000000000";
constexpr const char* Buttons[] = {
    "san14.press.y", "san14.press.up", "san14.press.down", "san14.press.a", "san14.press.b",
    "san14.press.information"
};
constexpr char MapAssetPrefix[] = "module:san14.faction-map/";
constexpr char SwatchAssetPrefix[] = "module:san14.faction-color/";
constexpr uint64_t TouchGraceMs = 300;
constexpr uint64_t SummaryGraceMs = 2000;

struct Module {
    GameState state;
    GameState last_valid;
    GameState overview;
    CommandEntries display_entries{};
    std::optional<Command> display_dialog;
    std::array<int, CommandSlots> order;
    Navigation navigation;
    LiveState live;
    SystemHud hud;
    std::optional<Command> queued_command;
    uint64_t last_valid_at = 0;
    uint64_t overview_at = 0;
    uint64_t queued_at = 0;
    Button shortcut = Button::None;
    uint64_t shortcut_at = 0;
    uint64_t shortcut_epoch = 0;
    uint64_t last_shortcut = 0;
    std::atomic<uint64_t> map_tables = 0;
    std::vector<FactionLegendEntry> faction_legend;
    uint64_t map_revision = 0;
    uint64_t map_updated_at = 0;
    int map_date = -1;
    bool map_visible = false;
};

uint64_t NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

bool InRange(int64_t value, int64_t limit) {
    return value >= 0 && value < limit;
}

bool CanReadCommands(Screen screen) {
    return screen == Screen::Map || screen == Screen::Categories ||
           screen == Screen::Commands || screen == Screen::Dialog;
}

bool ReadBindings(Module& module, const EdenDsmodHostApi& host) {
    auto& state = module.state;
    state = {};
    const auto get = [&](const char* name) {
        return host.get_i64(host.userdata, name, -1);
    };
    const auto screen = get("san14.live.screen");
    const auto edition = get("@flag:san14.edition");
    if (get("__aux_present") != 1 || (edition != 1 && edition != 2) ||
        get("san14.live.edition") != edition || !InRange(screen, static_cast<int>(Screen::Dialog) + 1)) {
        return false;
    }

    state.sample = host.get_tick(host.userdata) + 1;
    state.player_input_epoch = static_cast<uint64_t>(
        host.get_i64(host.userdata, "san14.live.physical_input_epoch", 0));
    state.screen = static_cast<Screen>(screen);
    if (state.screen == Screen::Unknown) {
        return false;
    }
    if (state.screen == Screen::Transition) {
        return true;
    }
    if (state.screen == Screen::Dialog || state.screen == Screen::Commands) {
        const auto category = get("san14.live.category");
        if (!InRange(category, CategoryCount)) {
            return false;
        }
        state.category = static_cast<int>(category);
        state.back_to_categories = get("san14.live.back_to_categories") == 1;
        if (state.screen == Screen::Dialog) {
            const auto item = get("san14.live.dialog");
            if (!InRange(item, CommandSlots)) {
                return false;
            }
            state.dialog = Command{state.category, static_cast<int>(item)};
            state.dialog_has_no_changes = get("san14.live.dialog_empty") == 1;
        }
    }
    if (state.screen == Screen::Categories || state.screen == Screen::Commands) {
        const int limit = state.screen == Screen::Categories ? CategoryCount : CommandSlots;
        const auto count = get("san14.live.menu_count");
        const auto focus = get("san14.live.focus");
        if (!InRange(focus, limit) || count <= 0 || count > limit) {
            return false;
        }
        unsigned seen = 0;
        for (int i = 0; i < count; ++i) {
            char point[40];
            std::snprintf(point, sizeof(point), "san14.live.menu_order%d", i);
            const auto id = get(point);
            if (!InRange(id, limit) || (seen & (1u << id))) {
                return false;
            }
            module.order[i] = static_cast<int>(id);
            seen |= 1u << id;
        }
        if (!(seen & (1u << focus))) {
            return false;
        }
        state.menu = {std::span(module.order).first(static_cast<size_t>(count)),
                      static_cast<int>(focus), get("san14.live.wraps") == 1};
    }

    for (int i = 0; i < CategoryCount; ++i) {
        char visible_name[40], open_name[40];
        std::snprintf(visible_name, sizeof(visible_name), "san14.live.visible%d", i);
        std::snprintf(open_name, sizeof(open_name), "san14.live.opens_dialog%d", i);
        const auto visible = get(visible_name);
        const auto open = get(open_name);
        if (!InRange(visible, 1 << CommandSlots) || !InRange(open, 1 << CommandSlots) || (open & ~visible)) {
            return false;
        }
        for (int j = 0; j < CommandSlots; ++j) {
            state.entries[i][j] = !(visible & (1 << j)) ? Entry::Hidden :
                                   (open & (1 << j)) ? Entry::OpensDialog : Entry::Disabled;
        }
    }
    return true;
}

void PublishRows(const Module& module, const EdenDsmodHostApi& host, bool live) {
    const auto width = host.get_i64(host.userdata, "@screen.pane_w", 0);
    const auto height = host.get_i64(host.userdata, "@screen.pane_h", 0);
    const bool narrow = width > 0 && height * 4 > width * 3;
    for (int category = 0; category < CategoryCount; ++category) {
        int row = 0;
        for (int item = 0; item < CommandSlots; ++item) {
            const auto entry = module.display_entries[category][item];
            if (entry == Entry::Hidden || entry == Entry::Unread) {
                continue;
            }
            const int id = category * CommandSlots + item;
            const bool active = module.display_dialog == Command{category, item};
            const bool can_open = live && (entry == Entry::OpensDialog || entry == Entry::CheckInGame);
            const auto publish = [&](const char* property, int64_t value) {
                char key[40];
                std::snprintf(key, sizeof(key), "san14.row%d.%s", category * CommandSlots + row, property);
                host.publish_i64(host.userdata, key, value);
            };
            publish("id", id);
            publish(active ? "current" : can_open ? "ready" : "disabled", 1);
            if (category == 0) {
                host.publish_i64(host.userdata, "san14.campaign_visible", 1);
            }
            ++row;
        }
        char heading[32];
        std::snprintf(heading, sizeof(heading), "san14.scroll%d.height", category);
        host.publish_i64(host.userdata, heading, narrow ? row * 131 : 753);
    }
}

void PublishNumber(const EdenDsmodHostApi& host, const char* key, std::optional<uint64_t> value) {
    if (!value) {
        host.publish_text(host.userdata, key, "—");
        return;
    }
    char text[32]{};
    auto* digit = std::end(text) - 1;
    auto remaining = *value;
    for (unsigned group = 0;;) {
        *--digit = static_cast<char>('0' + remaining % 10);
        remaining /= 10;
        if (!remaining) break;
        if (++group == 3) {
            *--digit = ',';
            group = 0;
        }
    }
    host.publish_text(host.userdata, key, digit);
}

void PublishOverview(const GameState& game, const EdenDsmodHostApi& host) {
    if (!host.publish_text) return;
    char text[40];
    if (game.year > 0 && game.month > 0 && game.ten_day >= 0 && game.ten_day < 3) {
        constexpr const char* Decades[] = {"上旬", "中旬", "下旬"};
        std::snprintf(text, sizeof(text), "%d年 %d月 %s", game.year, game.month,
                      Decades[game.ten_day]);
        host.publish_text(host.userdata, "san14.force.date", text);
    } else host.publish_text(host.userdata, "san14.force.date", "—");
    if (game.orders >= 0) std::snprintf(text, sizeof(text), "%d", game.orders);
    host.publish_text(host.userdata, "san14.force.orders", game.orders >= 0 ? text : "—");
    const auto publish = [&](const char* key, uint64_t FactionTotals::*field) {
        PublishNumber(host, key, game.faction ? std::optional{(*game.faction).*field} : std::nullopt);
    };
    publish("san14.force.gold", &FactionTotals::gold);
    publish("san14.force.food", &FactionTotals::food);
    publish("san14.force.troops", &FactionTotals::troops);
    publish("san14.force.officers", &FactionTotals::officers);
}

void PublishPress(const EdenDsmodHostApi& host, Button press) {
    for (size_t i = 0; i < std::size(Buttons); ++i) {
        host.publish_i64(host.userdata, Buttons[i], static_cast<size_t>(press) == i + 1);
    }
    host.publish_i64(host.userdata, "san14.press_pending", press != Button::None);
}

void PublishMapLegend(const Module& module, const EdenDsmodHostApi& host) {
    const auto width = host.get_i64(host.userdata, "@screen.pane_w", 0);
    const auto height = host.get_i64(host.userdata, "@screen.pane_h", 0);
    const auto count = module.faction_legend.size();
    const auto rows = width > 0 && height * 4 > width * 3 ? (count + 1) / 2 : count;
    host.publish_i64(host.userdata, "san14.faction_legend.height", rows * 56);
    for (size_t i = 0; i < count; ++i) {
        const auto& entry = module.faction_legend[i];
        char key[48];
        std::snprintf(key, sizeof(key), "san14.legend%zu.visible", i);
        host.publish_i64(host.userdata, key, 1);
        if (entry.player) {
            std::snprintf(key, sizeof(key), "san14.legend%zu.player", i);
            host.publish_i64(host.userdata, key, 1);
        }
        std::snprintf(key, sizeof(key), "san14.legend%zu.name", i);
        host.publish_text(host.userdata, key, entry.name.c_str());
        std::snprintf(key, sizeof(key), "san14.legend%zu.color", i);
        char source[48];
        std::snprintf(source, sizeof(source), "%s%06x", SwatchAssetPrefix, entry.color);
        host.publish_text(host.userdata, key, source);
    }
}

void PublishMap(Module& module, const EdenDsmodHostApi& host, uint64_t now) {
    const auto tables = module.overview.faction ? module.live.FactionTables() : 0;
    host.publish_i64(host.userdata, "san14.faction_map.available", tables != 0);
    module.map_tables.store(tables);
    const auto* page = host.get_text ? host.get_text(host.userdata, "__page") : nullptr;
    if (!tables || !page || std::string_view(page) != "faction_map" || !host.publish_text) {
        module.map_visible = false;
        return;
    }
    const auto& overview = module.overview;
    const int date = overview.year * 100 + overview.month * 3 + overview.ten_day;
    const uint64_t interval = module.faction_legend.empty() ? 750 : 5000;
    if (!module.map_visible || date != module.map_date || now - module.map_updated_at >= interval) {
        if (!module.map_visible || date != module.map_date) module.faction_legend.clear();
        if (auto legend = ReadFactionLegend(host, tables)) module.faction_legend = std::move(*legend);
        ++module.map_revision;
        module.map_date = date;
        module.map_updated_at = now;
        module.map_visible = true;
    }
    const auto publish = [&](const char* name, uint64_t revision) {
        char source[64];
        std::snprintf(source, sizeof(source), "%s%llu", MapAssetPrefix,
                      static_cast<unsigned long long>(revision));
        host.publish_text(host.userdata, name, source);
    };
    if (module.map_revision > 1 && now - module.map_updated_at < 1200) {
        // Keep the most recent image on screen while the asset worker renders its successor.
        publish("san14.faction_map.previous", module.map_revision - 1);
    }
    publish("san14.faction_map.source", module.map_revision);
    PublishMapLegend(module, host);
}

void Sample(void* instance, const EdenDsmodHostApi* host) {
    auto& module = *static_cast<Module*>(instance);
    const auto now = NowMs();
    auto press = Button::None;
    const bool bindings = host->get_i64(host->userdata, "san14.live.screen", -1) >= 0;
    const bool sampled = bindings ? ReadBindings(module, *host) : module.live.Read(*host, module.state);
    const bool ready = sampled && CanReadCommands(module.state.screen);
    const bool transitioning = sampled && module.state.screen == Screen::Transition;
    if (sampled && module.state.year > 0) {
        module.overview = module.state;
        module.overview_at = now;
    }
    if (module.queued_command && now - module.queued_at > TouchGraceMs) module.queued_command.reset();
    if (ready) {
        if (module.queued_command) {
            const auto& previous = module.last_valid;
            const auto& current = module.state;
            if (current.screen == previous.screen && current.category == previous.category &&
                current.menu.focus == previous.menu.focus && current.dialog == previous.dialog &&
                current.player_input_epoch == previous.player_input_epoch) {
                module.navigation.Request(*module.queued_command, current, now);
            }
            module.queued_command.reset();
        }
        press = module.navigation.Update(module.state, now);
        module.last_valid = module.state;
        module.last_valid_at = now;
        if (!module.navigation.Pending()) {
            module.display_entries = module.state.entries;
            module.display_dialog = module.state.dialog;
        }
    } else {
        module.state = {};
        GameState waiting{};
        waiting.sample = host->get_tick(host->userdata) + 1;
        waiting.screen = Screen::Transition;
        waiting.player_input_epoch = module.last_valid.player_input_epoch;
        module.navigation.Update(waiting, now);
    }
    if (module.shortcut != Button::None && (ready || now - module.shortcut_at > TouchGraceMs)) {
        if (press == Button::None && ready && module.state.screen == Screen::Map &&
            module.state.player_input_epoch == module.shortcut_epoch && !module.navigation.Pending()) {
            press = module.shortcut;
            module.last_shortcut = now;
        }
        module.shortcut = Button::None;
    }
    const bool recent = module.last_valid.sample && now - module.last_valid_at <= TouchGraceMs;
    host->publish_i64(host->userdata, "san14.commands_ready", module.last_valid.sample != 0);
    host->publish_i64(host->userdata, "san14.information_ready",
                      (ready || recent) && module.last_valid.screen == Screen::Map &&
                      !module.navigation.Pending() && now - module.last_shortcut > 250);
    if (host->get_i64(host->userdata, "__aux_present", 0) == 1) module.hud.Publish(*host);
    if (now - module.overview_at > SummaryGraceMs) module.overview = {};
    PublishOverview(module.overview, *host);
    PublishMap(module, *host, now);
    PublishPress(*host, press);
    // Keep the last confirmed appearance during animation. Action still checks
    // the shorter touch grace period and refuses overlapping requests.
    const bool keep_rows = module.navigation.Pending() ||
        (transitioning && module.last_valid.sample && now - module.last_valid_at <= NativeDialogTimeoutMs);
    PublishRows(module, *host, ready || recent || keep_rows);
}

void Tick(void* instance, const EdenDsmodHostApi* host) {
    // The host invokes sample and tick during the same visible frame. Only sample may
    // advance the navigation or it consumes a pulse before enforce sees it.
    if (host->get_i64(host->userdata, "__aux_present", 0) == 0) {
        auto& module = *static_cast<Module*>(instance);
        module.state = {};
        module.last_valid = {};
        module.overview = {};
        module.display_entries = {};
        module.display_dialog.reset();
        module.navigation.Cancel();
        module.shortcut = Button::None;
        module.queued_command.reset();
        module.hud.Stop();
        PublishPress(*host, Button::None);
        module.live.Hide();
        module.map_tables.store(0);
        module.map_visible = false;
        module.faction_legend.clear();
    }
}

EdenDsmodBool Action(void* instance, const char* name, int64_t argument) {
    auto& module = *static_cast<Module*>(instance);
    const auto now = NowMs();
    if (!module.last_valid.sample || now - module.last_valid_at > TouchGraceMs ||
        module.navigation.Pending() || module.queued_command || module.shortcut != Button::None) {
        return EDEN_DSMOD_FALSE;
    }
    if (name && std::string_view(name) == "shortcut") {
        if (argument != 1 || module.last_valid.screen != Screen::Map ||
            now - module.last_shortcut <= 250) return EDEN_DSMOD_FALSE;
        module.shortcut = Button::Information;
        module.shortcut_at = now;
        module.shortcut_epoch = module.last_valid.player_input_epoch;
        return EDEN_DSMOD_TRUE;
    }
    if (!name || std::string_view(name) != "open" || !InRange(argument, CategoryCount * CommandSlots)) {
        return EDEN_DSMOD_FALSE;
    }
    const int category = static_cast<int>(argument) / CommandSlots;
    int row = static_cast<int>(argument) % CommandSlots;
    for (int item = 0; item < CommandSlots; ++item) {
        const auto entry = module.display_entries[category][item];
        if (entry != Entry::Unread && entry != Entry::Hidden && row-- == 0) {
            const Command target{category, item};
            if (CanReadCommands(module.state.screen)) return module.navigation.Request(target, module.state, now);
            if (entry != Entry::OpensDialog && entry != Entry::CheckInGame) return EDEN_DSMOD_FALSE;
            module.queued_command = target;
            module.queued_at = now;
            return EDEN_DSMOD_TRUE;
        }
    }
    return EDEN_DSMOD_FALSE;
}

EdenDsmodBool LoadImage(void* instance, const EdenDsmodHostApi* host, const char* key,
                        void* receiver, EdenDsmodImageSink sink) {
    if (!key || !sink) return EDEN_DSMOD_FALSE;
    std::string_view source(key);
    if (source.starts_with(MapAssetPrefix)) {
        const auto& module = *static_cast<const Module*>(instance);
        return LoadFactionMap(*host, module.map_tables.load(), receiver, sink);
    }
    if (!source.starts_with(SwatchAssetPrefix)) return EDEN_DSMOD_FALSE;
    source.remove_prefix(sizeof(SwatchAssetPrefix) - 1);
    uint32_t color = 0;
    const auto result = std::from_chars(source.data(), source.data() + source.size(), color, 16);
    if (source.size() != 6 || result.ec != std::errc{} ||
        result.ptr != source.data() + source.size()) return EDEN_DSMOD_FALSE;
    const std::array<uint8_t, 4> pixel{static_cast<uint8_t>(color >> 16),
                                      static_cast<uint8_t>(color >> 8),
                                      static_cast<uint8_t>(color), 255};
    sink(receiver, 1, 1, pixel.data(), pixel.size());
    return EDEN_DSMOD_TRUE;
}

EdenDsmodBool SupportsBuild(const char* build) {
    return build && std::strcmp(build, San14Build) == 0;
}

void* Create(const EdenDsmodHostApi* host, const char*) {
    return host->get_tick && host->get_i64 && host->publish_i64 ? new (std::nothrow) Module{} : nullptr;
}

const EdenDsmodModuleApi Api = {
    EDEN_DSMOD_MODULE_ABI_VERSION, sizeof(EdenDsmodModuleApi), 0, EDEN_DSMOD_MODULE_ABI_HASH,
    TitleId, "SAN14 force commands", EDEN_DSMOD_CAP_EXTENSIONS | EDEN_DSMOD_CAP_TICK_WHEN_HIDDEN,
    SupportsBuild, Create, [](void* instance) { delete static_cast<Module*>(instance); }, Sample, Tick
};

const EdenDsmodModuleExtensions Extensions = {
    EDEN_DSMOD_EXT_VERSION, sizeof(EdenDsmodModuleExtensions), EDEN_DSMOD_EXT_HASH,
    [](void*, const EdenDsmodHostExtensions*) {}, Action, LoadImage
};

} // namespace

const EdenDsmodModuleApi* eden_dsmod_get_module(uint32_t version, uint64_t hash) {
    return version == Api.abi_version && hash == Api.abi_hash ? &Api : nullptr;
}

const EdenDsmodModuleExtensions* eden_dsmod_get_extensions(uint32_t version, uint64_t hash) {
    return version == Extensions.version && hash == Extensions.abi_hash ? &Extensions : nullptr;
}
