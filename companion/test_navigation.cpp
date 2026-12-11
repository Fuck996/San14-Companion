#include "dsmod_module_extensions.h"
#include "live_state.h"
#include "navigation.h"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

using namespace san14;

namespace {

struct SimulatedGame {
    explicit SimulatedGame(const std::array<int, CategoryCount>& counts) {
        state.sample = 1;
        state.screen = Screen::Map;
        for (int category = 0; category < CategoryCount; ++category) {
            if (!counts[category]) {
                continue;
            }
            categories.push_back(category);
            for (int item = 0; item < counts[category]; ++item) {
                commands[category].push_back(item);
                state.entries[category][item] = Entry::OpensDialog;
            }
        }
    }

    void Press(Button button) {
        const auto screen = state.screen;
        switch (button) {
        case Button::Y:
            assert(screen == Screen::Map);
            state.menu = {categories, categories.front(), true};
            state.screen = Screen::Categories;
            break;
        case Button::B:
            assert(screen == Screen::Dialog || screen == Screen::Commands);
            assert(screen != Screen::Dialog || state.dialog_has_no_changes);
            state.menu = {categories, state.category, true};
            state.screen = Screen::Categories;
            state.dialog.reset();
            break;
        case Button::Down:
        case Button::Up: {
            auto& menu = state.menu;
            assert(screen == Screen::Categories || screen == Screen::Commands);
            const auto count = static_cast<int>(menu.order.size());
            const auto cursor = std::ranges::find(menu.order, menu.focus) - menu.order.begin();
            menu.focus = menu.order[(cursor + (button == Button::Down ? 1 : count - 1)) % count];
            break;
        }
        case Button::A:
            assert(screen == Screen::Categories || screen == Screen::Commands);
            if (screen == Screen::Categories) {
                state.category = state.menu.focus;
                state.menu = {commands[state.category], commands[state.category].front(), true};
                state.screen = Screen::Commands;
                state.back_to_categories = true;
            } else {
                assert(state.entries[state.category][state.menu.focus] == Entry::OpensDialog);
                state.dialog = Command{state.category, state.menu.focus};
                state.screen = Screen::Dialog;
                state.dialog_has_no_changes = true;
            }
            break;
        default:
            assert(false);
        }
        ++state.sample;
    }

    GameState state;
    std::vector<int> categories;
    std::array<std::vector<int>, CategoryCount> commands;
};

void Open(SimulatedGame& game, Command target, Button first) {
    Navigation nav;
    assert(nav.Request(target, game.state, 0));
    assert(nav.Update(game.state, 10) == Button::None);
    ++game.state.sample;
    auto press = nav.Update(game.state, 20);
    assert(press == first);
    for (uint64_t time = 20; time < 5000 && press != Button::None; time += 150) {
        assert(nav.Update(game.state, time + 4) == Button::None);
        game.Press(press);
        assert(nav.Update(game.state, time + 20) == Button::None);
        game.state.sample += 8;
        press = nav.Update(game.state, time + 150);
    }
    assert(game.state.dialog == target);
    assert(nav.Update(game.state, 5100) == Button::None);
}

void CheckRefusals() {
    const Command target{2, 0};
    SimulatedGame game({0, 1, 2, 0, 0, 0, 0});
    Navigation nav;
    game.state.entries[2][0] = Entry::Hidden;
    assert(!nav.Request(target, game.state, 0));
    game.state.entries[2][0] = Entry::Disabled;
    assert(!nav.Request(target, game.state, 0));
    game.state.entries[2][0] = Entry::OpensDialog;

    assert(nav.Request(target, game.state, 0));
    ++game.state.sample;
    assert(nav.Update(game.state, 10) == Button::Y);
    assert(!nav.Request({2, 1}, game.state, 20));
    assert(nav.Update(game.state, 900) == Button::None);
    game.Press(Button::Y);
    assert(nav.Update(game.state, 910) == Button::None);  // no late acknowledgement

    assert(nav.Request(target, game.state, 1000));
    ++game.state.sample;
    ++game.state.player_input_epoch;
    assert(nav.Update(game.state, 1010) == Button::None);
    assert(nav.Update(game.state, 1100) == Button::None);

    Open(game, target, Button::Down);
    game.state.dialog_has_no_changes = false;
    assert(!nav.Request({2, 1}, game.state, 1200));
    game.state.dialog_has_no_changes = true;
    Open(game, {2, 1}, Button::B);

    game.Press(Button::B);
    assert(nav.Request(target, game.state, 2000));
    ++game.state.sample;
    assert(nav.Update(game.state, 2010) == Button::A);
    game.Press(Button::A);
    game.state.category = 1;  // wrong native menu, even though the input appeared to be accepted
    assert(nav.Update(game.state, 2160) == Button::None);
    assert(nav.Update(game.state, 2320) == Button::None);
}

void CheckReleaseAndAcknowledgement() {
    SimulatedGame game({0, 1, 2, 0, 0, 0, 0});
    Navigation nav;
    assert(nav.Request({2, 0}, game.state, 0));
    ++game.state.sample;
    assert(nav.Update(game.state, 10) == Button::Y);
    game.Press(Button::Y);
    assert(nav.Update(game.state, 30) == Button::None);
    game.Press(Button::Down);
    assert(nav.Update(game.state, 50) == Button::None);
    assert(!nav.Pending());  // first observed category focus changed before release

    game.state.sample += 8;
    assert(nav.Request({2, 0}, game.state, 150));
    ++game.state.sample;
    assert(nav.Update(game.state, 160) == Button::A);
    game.Press(Button::A);
    assert(nav.Update(game.state, 180) == Button::None);
    game.state.sample += 8;
    assert(nav.Update(game.state, 310) == Button::A);
    game.Press(Button::A);
    assert(nav.Update(game.state, 330) == Button::None);
    assert(!nav.Pending());
    assert(nav.Request({2, 1}, game.state, 340));
    ++game.state.sample;
    assert(nav.Update(game.state, 350) == Button::None);
    assert(nav.Update(game.state, 470) == Button::None);  // elapsed time alone is insufficient
    game.state.sample += 3;
    assert(nav.Update(game.state, 488) == Button::B);
}

void CheckLiveAvailabilityBeforeOpening() {
    SimulatedGame game({0, 0, 2, 0, 0, 0, 0});
    Navigation nav;
    game.state.entries[2][0] = Entry::CheckInGame;
    assert(nav.Request({2, 0}, game.state, 0));
    ++game.state.sample;
    assert(nav.Update(game.state, 10) == Button::Y);
    game.Press(Button::Y);
    game.state.sample += 8;
    assert(nav.Update(game.state, 160) == Button::A);
    game.Press(Button::A);
    game.state.entries[2][0] = Entry::Disabled;
    game.state.sample += 8;
    assert(nav.Update(game.state, 310) == Button::None);
    assert(!nav.Pending());
    assert(!game.state.dialog);
}

void CheckNativeDialogReturnToMap() {
    SimulatedGame game({0, 1, 2, 0, 0, 0, 0});
    Open(game, {2, 0}, Button::Y);
    game.state.dialog_has_no_changes = false;
    game.state.dialog_uses_native_back = true;
    Navigation navigation;
    assert(navigation.Request({1, 0}, game.state, 0));
    ++game.state.sample;
    assert(navigation.Update(game.state, 10) == Button::B);
    game.state.screen = Screen::Transition;
    ++game.state.sample;
    assert(navigation.Update(game.state, 90) == Button::None);
    ++game.state.sample;
    assert(navigation.Update(game.state, 805) == Button::None);
    assert(navigation.Pending());
    game.state.screen = Screen::Map;
    game.state.dialog.reset();
    game.state.sample += 8;
    assert(navigation.Update(game.state, 820) == Button::Y);
}

template <uint64_t HeapOffset = 0>
void CheckClosedMapWithPageBoundedAbi() {
    constexpr uint64_t main = 0x2000000000;
    constexpr uint64_t heap_begin = 0x1000000000;
    constexpr uint64_t heap = heap_begin + HeapOffset;
    constexpr uint64_t panel = heap + 0x2200;
    constexpr uint64_t hud = heap + 0x100;
    constexpr uint64_t categories = heap + 0x600;
    constexpr uint64_t commands = heap + 0xb00;
    auto memory = std::vector<uint8_t>(0x6000);
    const auto put = [&]<class T>(uint64_t address, T value) {
        std::memcpy(memory.data() + (address - heap), &value, sizeof(value));
    };
    put(panel, main + 0x2752920);
    put(panel + 8, hud);
    put(panel + 0x40, 0xfu);
    put(panel + 0x1b0, commands);
    put(panel + 0x1c0, categories);
    put(hud, main + 0x26dde38);
    put(categories, main + 0x2752e18);
    put(categories + 8, panel);
    put(commands, main + 0x2752ac8);
    put(commands + 8, panel);
    constexpr uint64_t map_view = heap + 0xe00;
    constexpr uint64_t canvas = heap + 0x1200;
    constexpr uint64_t summary_group = heap + 0x1600;
    constexpr uint64_t summary = heap + 0x1a00;
    put(hud + 0xb8, map_view);
    put(map_view + 8, canvas);
    put(canvas, main + 0x26de338);
    put(canvas + 0x1b0, summary_group);
    put(summary_group, main + 0x27541c8);
    put(summary_group + 8, canvas);
    put(summary_group + 0x1b0, summary);
    put(summary, main + 0x2754370);
    put(summary + 8, summary_group);
    put(summary + 0x1a8, 11u);
    put(summary + 0x1b0, uint16_t{207});
    put(summary + 0x1b2, uint8_t{5});
    put(summary + 0x1b3, uint8_t{21});
    put(summary + 0x1b8, 11u);
    for (uint32_t category = 1; category < CategoryCount; ++category) {
        const auto row = heap + 0x3000 + category * 0x200;
        put(categories + 0x1e8 + category * 8, row);
        put(row, main + 0x2748e20);
        put(row + 8, categories);
        put(row + 0x20, int32_t{-100});
        put(row + 0x40, 7u);
        put(row + 0x98, category);
    }

    EdenDsmodHostApi host{};
    host.main_base = main;
    host.userdata = &memory;
    host.get_tick = [](void*) -> uint64_t { return 1; };
    host.get_i64 = [](void*, const char* key, int64_t) -> int64_t {
        return std::strcmp(key, "@flag:san14.edition") == 0 ? 2 : 1;
    };
    host.get_heap_begin = [](void*) -> uint64_t { return heap_begin; };
    host.get_heap_end = [](void*) -> uint64_t { return heap + 0x6000; };
    host.get_read_pointer = [](void* data, uint64_t address, size_t length) -> const uint8_t* {
        const auto& bytes = *static_cast<std::vector<uint8_t>*>(data);
        return length <= 4096 - (address & 4095) && address >= heap &&
               address - heap + length <= bytes.size() ? bytes.data() + (address - heap) : nullptr;
    };
    host.read_memory = [](void* data, uint64_t address, void* out, size_t length) -> EdenDsmodBool {
        const auto& bytes = *static_cast<std::vector<uint8_t>*>(data);
        if (address == main + 0x278e648 && length == sizeof(uint64_t)) {
            std::memcpy(out, bytes.data(), length);
            return EDEN_DSMOD_TRUE;
        }
        if (address < heap || address - heap + length > bytes.size()) return EDEN_DSMOD_FALSE;
        std::memcpy(out, bytes.data() + (address - heap), length);
        return EDEN_DSMOD_TRUE;
    };
    host.log = [](void*, uint32_t, const char*) {};
    LiveState live;
    GameState state;
    const auto read_map = [&](LiveState& reader) {
        for (int sample = 0; sample < 256; ++sample) {
            if (reader.Read(host, state)) return true;
        }
        return false;
    };
    assert(read_map(live));
    assert(state.screen == Screen::Map);
    assert(state.entries[2][0] == Entry::CheckInGame);
    assert(state.entries[0][0] == Entry::Unread);
    assert(state.year == 207 && state.month == 5 && state.ten_day == 2 && state.orders == 11);

    constexpr uint64_t info_focus = heap + 0x4100;
    constexpr uint64_t city_info = heap + 0x4500;
    put(heap, info_focus);
    put(info_focus, main + 0x26bdb48);
    put(info_focus + 8, city_info);
    put(city_info, main + 0x26c00f0);
    put(city_info + 0x40, 7u);
    put(panel + 0x40, 0xeu);
    for (uint32_t category = 1; category < CategoryCount; ++category) {
        put(heap + 0x3000 + category * 0x200 + 0x40, 6u);
    }
    LiveState from_city_info;
    assert(read_map(from_city_info));
    assert(state.screen == Screen::Map);
    assert(state.entries[2][0] == Entry::CheckInGame);

    put(heap, uint64_t{0});
    put(panel + 0x40, 0xfu);
    LiveState from_plain_map;
    assert(read_map(from_plain_map));
    assert(state.screen == Screen::Map && state.entries[2][0] == Entry::CheckInGame);
    put(heap, info_focus);
    put(info_focus, main + 0x26d8b68);
    put(info_focus + 8, uint64_t{0});
    put(info_focus + 0x40, 0x87u);
    assert(from_plain_map.Read(host, state) && state.screen == Screen::Map);
    put(info_focus, main + 0x26bc988);
    put(info_focus + 8, city_info);
    put(city_info, main + 0x26c02a0);
    put(panel + 0x40, 0xeu);
    assert(from_plain_map.Read(host, state) && state.screen == Screen::Map);

    constexpr uint64_t proposal_focus = heap + 0x4800;
    constexpr uint64_t proposal_list = heap + 0x4a00;
    constexpr uint64_t proposal_panel = heap + 0x4c00;
    put(heap, proposal_focus);
    put(proposal_focus, main + 0x2747998);
    put(proposal_focus + 8, proposal_list);
    put(proposal_focus + 0x40, 0x87u);
    put(proposal_list, main + 0x272f2f0);
    put(proposal_list + 8, proposal_panel);
    put(proposal_list + 0x40, 7u);
    put(proposal_panel, main + 0x272fb78);
    put(proposal_panel + 0x40, 7u);
    for (uint32_t category = 1; category < CategoryCount; ++category) {
        put(heap + 0x3000 + category * 0x200 + 0x40, 0x47u);
    }
    assert(from_city_info.Read(host, state));
    assert(state.screen == Screen::Dialog && (state.dialog == Command{6, 0}));
    assert(!state.dialog_has_no_changes && state.dialog_uses_native_back && state.back_to_categories);
    put(proposal_panel + 0x40, 6u);
    assert(from_city_info.Read(host, state));
    assert(state.screen == Screen::Transition && !state.dialog);

    constexpr uint64_t diplomacy = heap + 0x3000 + 4 * 0x200;
    constexpr uint64_t command_rows = heap + 0x5000;
    put(panel + 0x40, 0xfu);
    put(commands + 0x40, 7u);
    put(diplomacy + 0x40, 0x107u);
    put(diplomacy + 0x1b0, 2u);
    for (uint32_t item = 0; item < 7; ++item) {
        const auto row = command_rows + item * 0x200;
        put(commands + 0x1b0 + item * 8, row);
        put(row, main + 0x2747998);
        put(row + 8, commands);
        put(row + 0x40, item == 1 ? 0x87u : 7u);
    }
    put(heap, command_rows + 0x200);
    LiveState from_alliance;
    assert(from_alliance.Read(host, state) && state.screen == Screen::Commands);
    assert(state.category == 4 && state.menu.focus == 1);

    // The verified alliance popup can outlive the selection and category widgets.
    put(panel + 0x40, 0xeu);
    put(commands + 0x40, 6u);
    put(diplomacy + 0x1b0, 0u);
    for (uint32_t category = 1; category < CategoryCount; ++category) {
        put(heap + 0x3000 + category * 0x200 + 0x40, 6u);
    }
    put(heap, info_focus);
    put(info_focus, main + 0x2747998);
    put(info_focus + 8, city_info);
    put(city_info, main + 0x2720db0);
    assert(from_alliance.Read(host, state));
    assert(state.screen == Screen::Dialog && (state.dialog == Command{4, 1}));
    assert(state.dialog_uses_native_back && state.entries[2][0] == Entry::CheckInGame);

    put(info_focus, main + 0x274fb40);
    assert(from_alliance.Read(host, state));
    assert(state.screen == Screen::Transition);
}

void CheckRelocatedFactionTables() {
    constexpr uint64_t heap = 0x1000000000;
    constexpr uint64_t main = 0x2000000000;
    constexpr uint64_t blocks = heap + 96 * 1024 * 1024;
    struct Memory {
        uint64_t tick = 0;
        unsigned pages = 0;
        std::vector<uint8_t> bytes = std::vector<uint8_t>(0x540000);
    } memory;
    const auto put = [&]<class T>(uint64_t address, T value) {
        std::memcpy(memory.bytes.data() + (address - blocks), &value, sizeof(value));
    };
    const auto make_tables = [&](uint64_t block, uint16_t year) {
        // The first city pointer sits at the end of a guest page.
        const auto table = block + 0x1ff8;
        const auto put_rows = [&](uint64_t slot, uint64_t type, uint64_t base,
                                  unsigned count, unsigned stride) {
            for (unsigned i = 0; i < count; ++i) {
                put(table + slot + 8 * i, base + stride * i);
                put(base + stride * i, main + type);
            }
        };
        const auto cities = block + 0x90000;
        const auto gates = block + 0x95000;
        const auto corps = block + 0x96000;
        const auto officers = block + 0xa0000;
        const auto world = block + 0x220000;
        put_rows(0, 0x26c5c20, cities, 52, 0x160);
        put_rows(0x1a0, 0x26c5d48, gates, 11, 0xb8);
        put_rows(0x398, 0x26c5230, corps, 52, 0x28);
        put_rows(0x65d18, 0x26c5800, officers, 1851, 0x220);
        put_rows(0x70b00, 0x26c51d8, block + 0x1a0000, 501, 0x1f8);
        for (uint16_t i = 1; i < 52; ++i) put(cities + 0x160 * i + 0x0c, i);
        for (uint16_t i = 1; i < 11; ++i) put(gates + 0xb8 * i + 0x0c, i);
        put(corps + 0x28 + 0x0c, uint8_t{1});
        put(cities + 0x160 + 0x2c, uint16_t{1});
        put(cities + 0x160 + 0x30, uint32_t{1954});
        put(cities + 0x160 + 0x34, uint32_t{29816});
        put(cities + 0x160 + 0x38, uint32_t{12208});
        put(officers + 0x220 + 0x0c, uint16_t{1});
        put(officers + 0x220 + 0x114, uint16_t{1});
        put(officers + 0x220 + 0x11a, uint8_t{1});
        put(table + 0x794b0, world);
        put(world, main + 0x26cbff0);
        put(world + 0x30, year);
        put(world + 0x32, uint8_t{8});
        put(world + 0x33, uint8_t{11});
        put(world + 0x36, uint8_t{1});
        return table;
    };
    const auto first = make_tables(blocks, 189);
    const auto second = make_tables(blocks + 0x300000, 190);

    EdenDsmodHostApi host{};
    host.userdata = &memory;
    host.main_base = main;
    host.get_tick = [](void* data) { return static_cast<Memory*>(data)->tick; };
    host.get_heap_begin = [](void*) -> uint64_t { return heap; };
    host.get_heap_end = [](void*) -> uint64_t { return blocks + 0x540000; };
    host.get_read_pointer = [](void* data, uint64_t address, size_t length) -> const uint8_t* {
        auto& memory = *static_cast<Memory*>(data);
        ++memory.pages;
        assert(length <= 4096 - address % 4096);
        return address >= blocks && address - blocks + length <= memory.bytes.size() ?
            memory.bytes.data() + address - blocks : nullptr;
    };
    host.read_memory = [](void* data, uint64_t address, void* out, size_t length) -> EdenDsmodBool {
        const auto& bytes = static_cast<Memory*>(data)->bytes;
        if (address < blocks || address - blocks + length > bytes.size()) return EDEN_DSMOD_FALSE;
        std::memcpy(out, bytes.data() + (address - blocks), length);
        return EDEN_DSMOD_TRUE;
    };

    FactionData factions;
    GameState state;
    state.year = 190;
    state.month = 8;
    state.ten_day = 1;
    state.orders = 10;
    const auto read_until = [&](uint64_t wanted, uint64_t panel) {
        for (int sample = 0; sample < 600; ++sample) {
            memory.pages = 0;
            ++memory.tick;
            factions.Read(host, panel, state);
            assert(memory.pages <= 128);
            if (factions.Tables() == wanted) {
                assert(state.faction);
                assert(state.faction->gold == 1954 && state.faction->food == 29816);
                assert(state.faction->troops == 12208 && state.faction->officers == 1);
                return true;
            }
        }
        return false;
    };
    // Reject an old but structurally valid world, then find the active one outside the fast range.
    assert(read_until(second, heap + 0x8000));
    put(blocks + 0x300000 + 0x220000, uint64_t{0});
    put(blocks + 0x220000 + 0x30, uint16_t{190});
    assert(read_until(first, blocks + 0x100));
}

struct HostFixture {
    uint64_t tick = 0;
    std::map<std::string, int64_t> input;
    std::map<std::string, int64_t> output;
};

void CheckModule() {
    const auto* api = eden_dsmod_get_module(EDEN_DSMOD_MODULE_ABI_VERSION, EDEN_DSMOD_MODULE_ABI_HASH);
    const auto* extension = eden_dsmod_get_extensions(EDEN_DSMOD_EXT_VERSION, EDEN_DSMOD_EXT_HASH);
    assert(api && extension && !api->supports_build("33E595CFF4FCB981"));
    HostFixture fixture;
    EdenDsmodHostApi host{};
    host.userdata = &fixture;
    host.get_tick = [](void* data) { return static_cast<HostFixture*>(data)->tick; };
    host.get_i64 = [](void* data, const char* key, int64_t fallback) {
        const auto& source = static_cast<HostFixture*>(data)->input;
        const auto found = source.find(key);
        return found == source.end() ? fallback : found->second;
    };
    host.publish_i64 = [](void* data, const char* key, int64_t value) {
        static_cast<HostFixture*>(data)->output[key] = value;
    };
    auto* module = api->create(&host, nullptr);
    assert(module);
    api->sample(module, &host);
    assert(!extension->on_action(module, "open", 25));
    assert(fixture.output.at("san14.press_pending") == 0);

    fixture.input = {{"__aux_present", 1}, {"san14.live.screen", 2},
                     {"@flag:san14.edition", 1}, {"san14.live.edition", 2}};
    api->sample(module, &host);
    assert(!extension->on_action(module, "open", 24));
    fixture.input["san14.live.edition"] = 1;
    for (int i = 0; i < CategoryCount; ++i) {
        fixture.input["san14.live.visible" + std::to_string(i)] = i == 2 ? 6 : 0;
        fixture.input["san14.live.opens_dialog" + std::to_string(i)] = i == 2 ? 2 : 0;
    }
    fixture.output.clear();
    api->sample(module, &host);
    assert(fixture.output.at("san14.row24.id") == 25);
    assert(fixture.output.at("san14.row24.ready") == 1);
    assert(fixture.output.at("san14.row25.id") == 26);
    assert(fixture.output.at("san14.row25.disabled") == 1);
    assert(!extension->on_action(module, "open", 26));
    assert(!extension->on_action(module, "open", 25));
    assert(extension->on_action(module, "open", 24));
    ++fixture.tick;
    api->sample(module, &host);
    api->tick(module, &host);
    assert(fixture.output.at("san14.press.y") == 1 && fixture.output.at("san14.press_pending") == 1);
    fixture.input["san14.live.screen"] = static_cast<int>(Screen::Transition);
    std::this_thread::sleep_for(std::chrono::milliseconds(350));
    fixture.output.clear();
    ++fixture.tick;
    api->sample(module, &host);
    assert(fixture.output.at("san14.row24.ready") == 1);
    assert(fixture.output.at("san14.row25.disabled") == 1);
    assert(!extension->on_action(module, "open", 24));
    assert(fixture.output.at("san14.press_pending") == 0);
    fixture.input["__aux_present"] = 0;
    api->tick(module, &host);
    assert(fixture.output.at("san14.press.y") == 0 && fixture.output.at("san14.press_pending") == 0);
    fixture.input["__aux_present"] = 1;
    fixture.input["san14.live.screen"] = static_cast<int>(Screen::Map);
    api->sample(module, &host);
    assert(fixture.output.at("san14.press.y") == 0 && fixture.output.at("san14.press_pending") == 0);

    api->destroy(module);
    module = api->create(&host, nullptr);
    assert(module);
    api->sample(module, &host);
    fixture.input.erase("san14.live.screen");
    api->sample(module, &host);
    assert(extension->on_action(module, "open", 24));
    assert(!extension->on_action(module, "open", 24));
    assert(fixture.output.at("san14.press_pending") == 0);
    fixture.input["san14.live.screen"] = 2;
    fixture.input["san14.live.physical_input_epoch"] = 1;
    ++fixture.tick;
    api->sample(module, &host);
    assert(fixture.output.at("san14.press_pending") == 0);
    fixture.input.erase("san14.live.screen");
    ++fixture.tick;
    api->sample(module, &host);
    assert(extension->on_action(module, "open", 24));
    fixture.input["san14.live.screen"] = 2;
    ++fixture.tick;
    api->sample(module, &host);
    assert(fixture.output.at("san14.press_pending") == 0);
    ++fixture.tick;
    api->sample(module, &host);
    assert(fixture.output.at("san14.press.y") == 1);
    api->destroy(module);
}

} // namespace

int main(int argc, char** argv) {
    assert(argc == 1 + CategoryCount);
    std::array<int, CategoryCount> counts{};
    for (int i = 0; i < CategoryCount; ++i) {
        counts[i] = std::atoi(argv[1 + i]);
        assert(counts[i] >= 0 && counts[i] <= CommandSlots);
    }
    for (int category = 0; category < CategoryCount; ++category) {
        for (int item = 0; item < counts[category]; ++item) {
            SimulatedGame game(counts);
            Open(game, {category, item}, Button::Y);
        }
    }
    CheckRefusals();
    CheckReleaseAndAcknowledgement();
    CheckLiveAvailabilityBeforeOpening();
    CheckNativeDialogReturnToMap();
    CheckClosedMapWithPageBoundedAbi();
    CheckClosedMapWithPageBoundedAbi<80 * 1024 * 1024>();
    CheckRelocatedFactionTables();
    CheckModule();
}
