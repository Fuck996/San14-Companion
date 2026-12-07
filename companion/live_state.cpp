#include "live_state.h"

#include <algorithm>
#include <cstring>

namespace san14 {
namespace {

// SAN14 1.1.1, 33E595CFF4FCB981. These identify live UI objects, independently
// of where the title or heap is mapped on a particular boot.
constexpr uint64_t FocusPointer = 0x278e648;
constexpr uint64_t HudClass = 0x26dde38;
constexpr uint64_t ForcePanelClass = 0x2752920;
constexpr uint64_t CategoryListClass = 0x2752e18;
constexpr uint64_t CommandListClass = 0x2752ac8;
constexpr uint64_t CategoryButtonClass = 0x2748e20;
constexpr uint64_t CommandButtonClass = 0x2747998;
constexpr uint64_t MapInfoFocusClass = 0x26bdb48;
constexpr uint64_t MapInfoPanelClass = 0x26c00f0;
constexpr uint64_t MapCursorClass = 0x26d8b68;
constexpr uint64_t MapSelectionClass = 0x26bc988;
constexpr uint64_t MapSelectionOwnerClass = 0x26c02a0;
constexpr uint64_t HudCanvasClass = 0x26de338;
constexpr uint64_t ForceSummaryGroupClass = 0x27541c8;
constexpr uint64_t ForceSummaryClass = 0x2754370;
constexpr uint64_t ProposalListClass = 0x272f2f0;
constexpr uint64_t ProposalPanelClass = 0x272fb78;
constexpr Command Proposal{6, 0};
struct DialogPath {
    Command command;
    std::array<uint64_t, 4> classes;
};

constexpr DialogPath NativeBackDialogs[] = {
    {{1, 0}, {0x272a850, 0x2729a88, 0x27298b8}},             // 施政
    {{1, 1}, {0x274fb40, 0x272ef00, 0x272e9b8, 0x272e7f0}}, // 官职
    {{1, 2}, {0x274da40, 0x2755fa8, 0x2737540}},             // 研究方策
    {{1, 6}, {0x274fb40, 0x272d4d8, 0x272d880, 0x272cf30}}, // 编制集团
    {{2, 0}, {CommandButtonClass, 0x2730970}},               // 探索
    {{2, 1}, {CommandButtonClass, 0x27551f8, 0x2726020}},     // 擢用
    {{2, 2}, {CommandButtonClass, 0x2737cb8}},               // 雇用
    {{2, 3}, {CommandButtonClass, 0x272ae60}},               // 名品
    {{2, 4}, {CommandButtonClass, 0x2730148}},               // 奖赏
    {{2, 7}, {0x274fb40, 0x26c7098, 0x26c7440, 0x26c6ad0}}, // 流放
    {{2, 8}, {CommandButtonClass, 0x27551f8, 0x272c0b0}},     // 学习
    {{3, 1}, {CommandButtonClass, 0x2731578}},               // 离间
    {{3, 3}, {CommandButtonClass, 0x2731310}},               // 驱虎吞狼
    {{3, 4}, {CommandButtonClass, 0x27310a8}},               // 二虎竞食
    {{3, 6}, {CommandButtonClass, 0x27317e0}},               // 流言
    {{4, 0}, {CommandButtonClass, 0x2720b20}},               // 亲善
    {{4, 1}, {CommandButtonClass, 0x2720db0}},               // 同盟
    {{4, 6}, {CommandButtonClass, 0x27217f0}},               // 交换
    {{5, 1}, {CommandButtonClass, 0x2750318}},               // 侦察
};
constexpr unsigned Shown = 0x01;
constexpr unsigned Enabled = 0x04;
constexpr unsigned HasFocus = 0x80;
constexpr unsigned SubmenuOpen = 0x100;
constexpr std::array<int, CategoryCount> CompleteCounts{2, 7, 10, 7, 7, 3, 4};

template <class Value>
bool ReadAt(const EdenDsmodHostApi& host, uint64_t address, Value& out) {
    return address && host.read_memory(host.userdata, address, &out, sizeof(out));
}

struct Widget {
    uint64_t type = 0;
    uint64_t owner = 0;
    int x = 0;
    unsigned flags = 0;
    unsigned id = 0;
    unsigned selection = 0;
};

template <class Value, size_t N>
Value Field(const std::array<uint8_t, N>& bytes, size_t offset) {
    Value value;
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}

bool ReadWidget(const EdenDsmodHostApi& host, uint64_t address, Widget& widget) {
    std::array<uint8_t, 0x1b4> bytes{};
    if (!ReadAt(host, address, bytes)) {
        return false;
    }
    widget = {Field<uint64_t>(bytes, 0) - host.main_base, Field<uint64_t>(bytes, 8),
              Field<int32_t>(bytes, 0x20), Field<uint32_t>(bytes, 0x40),
              Field<uint32_t>(bytes, 0x98), Field<uint32_t>(bytes, 0x1b0)};
    return true;
}

struct Panel {
    uint64_t categories = 0;
    uint64_t commands = 0;
    Widget category_list;
    Widget command_list;
    Widget panel;
};

bool ReadPanel(const EdenDsmodHostApi& host, uint64_t address, Panel& panel) {
    Widget hud;
    return ReadWidget(host, address, panel.panel) && panel.panel.type == ForcePanelClass &&
           ReadWidget(host, panel.panel.owner, hud) && hud.type == HudClass &&
           ReadAt(host, address + 0x1c0, panel.categories) &&
           ReadAt(host, address + 0x1b0, panel.commands) &&
           ReadWidget(host, panel.categories, panel.category_list) &&
           panel.category_list.type == CategoryListClass && panel.category_list.owner == address &&
           ReadWidget(host, panel.commands, panel.command_list) &&
           panel.command_list.type == CommandListClass && panel.command_list.owner == address;
}

void ReadForceSummary(const EdenDsmodHostApi& host, uint64_t hud, GameState& state) {
    uint64_t map_view = 0, canvas = 0, group = 0, summary = 0;
    Widget widget;
    if (!ReadAt(host, hud + 0xb8, map_view) || !map_view ||
        !ReadAt(host, map_view + 8, canvas) || !ReadWidget(host, canvas, widget) ||
        widget.type != HudCanvasClass || !ReadAt(host, canvas + 0x1b0, group) ||
        !ReadWidget(host, group, widget) || widget.type != ForceSummaryGroupClass ||
        widget.owner != canvas || !ReadAt(host, group + 0x1b0, summary)) {
        return;
    }
    std::array<uint8_t, 0x1bc> contents{};
    if (!ReadAt(host, summary, contents) ||
        Field<uint64_t>(contents, 0) != host.main_base + ForceSummaryClass ||
        Field<uint64_t>(contents, 8) != group) return;

    const auto year = Field<uint16_t>(contents, 0x1b0);
    const auto month = contents[0x1b2];
    const auto day = contents[0x1b3];
    if (year < 100 || year > 999 || month < 1 || month > 12 || day < 1 || day > 30) return;
    state.year = year;
    state.month = month;
    state.ten_day = (day - 1) / 10;
    const auto orders = Field<uint32_t>(contents, 0x1a8);
    if (orders <= 9999 && orders == Field<uint32_t>(contents, 0x1b8)) state.orders = orders;
}

bool EntersOperation(int category, int item) {
    // These entries need separate confirmation that invoking their menu item
    // itself never applies an order immediately.
    return !(category == 0 && item == 1) && !(category == 6 && item == 1);
}

enum class ProposalState { Absent, Hidden, Open };

ProposalState ProposalVisibility(const EdenDsmodHostApi& host, Widget focus) {
    // Proposal switches to a separate audience screen and resets the force menu.
    // Its actions and proposal list belong to the same panel.
    bool shown = (focus.flags & Shown) != 0;
    if (focus.type != ProposalPanelClass && focus.type != ProposalListClass) {
        if (!ReadWidget(host, focus.owner, focus)) return ProposalState::Absent;
        shown = shown && (focus.flags & Shown);
    }
    if (focus.type == ProposalListClass) {
        if (!ReadWidget(host, focus.owner, focus)) return ProposalState::Absent;
        shown = shown && (focus.flags & Shown);
    }
    if (focus.type != ProposalPanelClass) return ProposalState::Absent;
    return shown ? ProposalState::Open : ProposalState::Hidden;
}

bool CanUseDialogBack(const EdenDsmodHostApi& host, Command command, Widget focus) {
    const auto it = std::ranges::find_if(NativeBackDialogs,
                                         [&](const auto& row) { return row.command == command; });
    if (it == std::end(NativeBackDialogs)) return false;
    for (size_t depth = 0; depth < it->classes.size(); ++depth) {
        if (focus.type != it->classes[depth] || !(focus.flags & Shown)) return false;
        const bool last = depth + 1 == it->classes.size() || !it->classes[depth + 1];
        if (last) return !focus.owner;
        if (!ReadWidget(host, focus.owner, focus)) return false;
    }
    return false;
}

} // namespace

bool LiveState::LocatePanel(const EdenDsmodHostApi& host) {
    if (host.get_tick(host.userdata) < retry_at_) return false;
    const auto begin = host.get_heap_begin(host.userdata);
    const auto end = host.get_heap_end(host.userdata);
    if (!host.main_base || !begin || end <= begin) return false;
    const auto limit = std::min<uint64_t>(end - begin, 64 * 1024 * 1024);
    // get_read_pointer is restricted to one guest page by the Companion ABI.
    constexpr uint64_t chunk = 4096;
    constexpr unsigned PagesPerSample = 128;
    const auto vtable = host.main_base + ForcePanelClass;
    for (unsigned pass = 0; pass < PagesPerSample && scan_offset_ < limit; ++pass) {
        const auto address = begin + scan_offset_;
        const auto size = std::min(limit - scan_offset_, chunk - (address & (chunk - 1)));
        scan_offset_ += size;
        const auto* bytes = host.get_read_pointer(host.userdata, address, size);
        if (!bytes) continue;
        const auto aligned = (sizeof(uint64_t) - address % sizeof(uint64_t)) % sizeof(uint64_t);
        for (auto offset = aligned; offset + sizeof(uint64_t) <= size; offset += sizeof(uint64_t)) {
            uint64_t value;
            std::memcpy(&value, bytes + offset, sizeof(value));
            if (value != vtable) continue;
            Panel candidate;
            if (ReadPanel(host, address + offset, candidate)) {
                panel_ = address + offset;
                scan_offset_ = 0;
                host.log(host.userdata, EDEN_DSMOD_LOG_INFO, "SAN14: found the force menu");
                return true;
            }
        }
    }
    if (scan_offset_ >= limit) {
        scan_offset_ = 0;
        retry_at_ = host.get_tick(host.userdata) + 120;
    }
    return false;
}

void LiveState::Hide() {
    last_command_.reset();
    observed_ = {};
    observed_date_ = -1;
    observed_orders_ = -1;
    campaign_seen_ = false;
    last_categories_ = 0;
    faction_.Reset();
}

bool LiveState::Read(const EdenDsmodHostApi& host, GameState& result) {
    if (!host.read_memory || !host.get_read_pointer || !host.get_heap_begin || !host.get_heap_end ||
        host.get_i64(host.userdata, "@flag:san14.edition", 0) != 2 ||
        host.get_i64(host.userdata, "__aux_present", 0) != 1) {
        return false;
    }
    uint64_t focus_ptr = 0;
    if (!ReadAt(host, host.main_base + FocusPointer, focus_ptr)) return false;
    Widget focus;
    if (focus_ptr && !ReadWidget(host, focus_ptr, focus)) return false;

    Panel panel;
    if (!ReadPanel(host, panel_, panel)) {
        const auto previous_panel = panel_;
        if (previous_panel && !panel_read_failed_) {
            panel_read_failed_ = true;
            return false;
        }
        panel_ = 0;
        if (focus.type == CategoryButtonClass || focus.type == CommandButtonClass) {
            Widget list;
            if (ReadWidget(host, focus.owner, list) &&
                (list.type == CategoryListClass || list.type == CommandListClass) &&
                ReadPanel(host, list.owner, panel)) {
                panel_ = list.owner;
            }
        }
        const bool found = panel_ || (LocatePanel(host) && ReadPanel(host, panel_, panel));
        if (panel_ != previous_panel) {
            Hide();
        }
        if (!found) return false;
    }
    panel_read_failed_ = false;

    // Map focus varies with the selected hex and with how the prior menu closed.
    // These three focus paths still respond to the original game's Y shortcut.
    Widget owner;
    const bool inspecting_map = focus.type == MapInfoFocusClass &&
        ReadWidget(host, focus.owner, owner) && owner.type == MapInfoPanelClass &&
        (owner.flags & Shown);
    const bool map_selection = focus.type == MapSelectionClass && (focus.flags & HasFocus) &&
        ReadWidget(host, focus.owner, owner) && owner.type == MapSelectionOwnerClass &&
        !owner.owner && (owner.flags & Shown);
    const bool map_cursor = focus.type == MapCursorClass && !focus.owner &&
        (focus.flags & HasFocus) && (panel.panel.flags & Shown);
    const bool closed_map_menu = !(panel.command_list.flags & Shown) &&
        (inspecting_map || map_selection || map_cursor || (!focus_ptr && (panel.panel.flags & Shown)));
    std::array<uint64_t, CategoryCount> categories{};
    if (!ReadAt(host, panel.categories + 0x1e8, categories)) return false;
    unsigned present = 0;
    int root_focus = -1, opened = -1;
    size_t root_count = 0;
    bool root_onscreen = false;
    std::array<int, CommandSlots> order{};
    for (const auto pointer : categories) {
        if (!pointer) continue;
        Widget row;
        if (!ReadWidget(host, pointer, row) || row.type != CategoryButtonClass ||
            row.owner != panel.categories || row.id >= CategoryCount) return false;
        if (!(row.flags & Shown) && (!closed_map_menu || (row.id == 0 && !campaign_seen_))) continue;
        present |= 1u << row.id;
        if ((row.flags & Enabled) != 0) order[root_count++] = static_cast<int>(row.id);
        if ((row.flags & Shown) && row.x > 0) root_onscreen = true;
        if (pointer == focus_ptr && (row.flags & HasFocus)) root_focus = static_cast<int>(row.id);
        if (row.selection == 2 && (row.flags & (SubmenuOpen | 0x40))) opened = static_cast<int>(row.id);
    }
    GameState state{};
    ReadForceSummary(host, panel.panel.owner, state);
    const int date = state.year > 0 ? state.year * 100 + state.month * 3 + state.ten_day : -1;
    if ((date >= 0 && date != observed_date_) ||
        (state.orders >= 0 && state.orders != observed_orders_)) observed_ = {};
    if (date >= 0) observed_date_ = date;
    if (state.orders >= 0) observed_orders_ = state.orders;
    const bool panel_shown = (panel.panel.flags & Shown) != 0;
    const auto proposal = !panel_shown && focus_ptr ?
                          ProposalVisibility(host, focus) : ProposalState::Absent;
    const bool command_popup = proposal == ProposalState::Absent && !panel_shown &&
        (focus.flags & Shown) && last_command_ &&
        focus.owner != panel.commands && focus.owner != panel.categories;
    const bool native_back = command_popup && CanUseDialogBack(host, *last_command_, focus);
    if (native_back || proposal == ProposalState::Open) {
        // Full-screen windows can hide every category row. Keep the list from the
        // map or force menu that opened this window until the game shows that menu again.
        present |= last_categories_;
    }
    const auto complete = [&] {
        if (state.screen == Screen::Map || state.screen == Screen::Categories ||
            state.screen == Screen::Commands) last_categories_ = present;
        if (!state.menu.order.empty()) {
            const auto size = state.menu.order.size();
            order_ = order;
            state.menu.order = std::span(order_).first(size);
        }
        faction_.Read(host, state);
        result = state;
        return true;
    };
    state.sample = host.get_tick(host.userdata) + 1;
    for (int category = 0; category < CategoryCount; ++category) {
        for (int item = 0; item < CompleteCounts[category]; ++item) {
            if (!(present & (1u << category))) continue;
            const auto known = observed_[category][item];
            state.entries[category][item] = known == Entry::Unread
                ? (EntersOperation(category, item) ? Entry::CheckInGame : Entry::Disabled)
                : known;
        }
    }

    if (closed_map_menu && !root_onscreen && (present & 0x7e) == 0x7e) {
        state.screen = Screen::Map;
        last_command_.reset();
        return complete();
    }
    if ((panel.panel.flags & Shown) && !(panel.command_list.flags & Shown) &&
        root_focus >= 0 && root_count > 0 && (present & 0x7e) == 0x7e) {
        campaign_seen_ = (present & 1u) != 0;
        state.screen = Screen::Categories;
        state.menu = {std::span(order).first(root_count), root_focus, true};
        last_command_.reset();
        return complete();
    }
    if ((panel.panel.flags & Shown) && (panel.command_list.flags & Shown) &&
        focus.type == CommandButtonClass && focus.owner == panel.commands && opened >= 0) {
        std::array<uint64_t, 15> commands{};
        if (!ReadAt(host, panel.commands + 0x1b0, commands)) return false;
        size_t count = 0;
        int current = -1;
        auto& entries = state.entries[opened];
        for (const auto pointer : commands) {
            if (!pointer) continue;
            Widget row;
            if (!ReadWidget(host, pointer, row) || row.type != CommandButtonClass ||
                row.owner != panel.commands) return false;
            if (!(row.flags & Shown)) continue;
            if (count >= entries.size()) return false;
            const int item = static_cast<int>(count);
            order[count++] = item;
            if (pointer == focus_ptr && (row.flags & HasFocus)) current = item;
            entries[item] = (row.flags & Enabled) && EntersOperation(opened, item)
                ? Entry::OpensDialog : Entry::Disabled;
        }
        if (count != static_cast<size_t>(CompleteCounts[opened]) || current < 0) return false;
        observed_[opened] = entries;
        state.screen = Screen::Commands;
        state.category = opened;
        state.menu = {std::span(order).first(count), current, false};
        state.back_to_categories = true;
        last_command_ = Command{opened, current};
        return complete();
    }

    if (proposal == ProposalState::Open) {
        state.screen = Screen::Dialog;
        state.category = Proposal.category;
        state.dialog = Proposal;
        state.back_to_categories = true;
        state.dialog_uses_native_back = true;
        last_command_.reset();
        return complete();
    }
    if (command_popup && (native_back || opened == last_command_->category)) {
        state.screen = Screen::Dialog;
        state.category = last_command_->category;
        state.dialog = last_command_;
        state.dialog_uses_native_back = native_back;
        state.back_to_categories = native_back;
        return complete();
    }
    state.screen = Screen::Transition;
    return complete();
}

} // namespace san14
