#pragma once

#include "dsmod_module_abi.h"
#include "faction_data.h"
#include "navigation.h"

namespace san14 {

class LiveState {
public:
    bool Read(const EdenDsmodHostApi& host, GameState& state);
    void Hide();
    uint64_t FactionTables() const { return faction_.Tables(); }

private:
    bool LocatePanel(const EdenDsmodHostApi& host);
    uint64_t panel_ = 0;
    uint64_t scan_offset_ = 0;
    uint64_t retry_at_ = 0;
    bool panel_read_failed_ = false;
    int observed_date_ = -1;
    int observed_orders_ = -1;
    bool campaign_seen_ = false;
    unsigned last_categories_ = 0;
    std::array<int, CommandSlots> order_{};
    CommandEntries observed_{};
    std::optional<Command> last_command_;
    FactionData faction_;
};

} // namespace san14
