#pragma once

#include "dsmod_module_extensions.h"
#include "heap_scan.h"
#include "navigation.h"

#include <string>
#include <vector>

namespace san14 {

struct FactionLegendEntry {
    std::string name;
    uint32_t color;
    bool player;
};

std::optional<std::vector<FactionLegendEntry>> ReadFactionLegend(
    const EdenDsmodHostApi& host, uint64_t tables);
EdenDsmodBool LoadFactionMap(const EdenDsmodHostApi& host, uint64_t tables,
                            void* receiver, EdenDsmodImageSink sink);

class FactionData {
public:
    void Read(const EdenDsmodHostApi& host, uint64_t panel, GameState& state);
    void Reset();
    uint64_t Tables() const { return city_table_; }

private:
    void LocateTables(const EdenDsmodHostApi& host, uint64_t panel, const GameState& state);

    uint64_t city_table_ = 0;
    HeapScan table_scan_;
    uint64_t next_sample_ = 0;
    uint64_t last_good_ = 0;
    int date_ = -1;
    int orders_ = -1;
    std::optional<FactionTotals> totals_;
};

} // namespace san14
