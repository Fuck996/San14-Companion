#include "faction_data.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <span>
#include <utility>
#include <vector>

namespace san14 {
namespace {

// Pointer-table and object layout for the supported Asian CE build.
// Table offsets are relative to the first city pointer.
struct Table {
    uint64_t offset;
    uint64_t type;
    size_t count;
    size_t stride;
};
constexpr Table Cities{0, 0x26c5c20, 52, 0x160};
constexpr Table Gates{0x1a0, 0x26c5d48, 11, 0xb8};
constexpr Table Forces{0x1f8, 0x26c5398, 52, 0x268};
constexpr Table Corps{0x398, 0x26c5230, 52, 0x28};
constexpr size_t LastCity = 46;
constexpr size_t FirstGate = 52;
constexpr size_t LastGate = 61;
constexpr int MapSide = 220;
constexpr Table Tiles{0x538, 0x26c5598, MapSide * MapSide, 0x20};
constexpr Table Buildings{0x5fd60, 0x26c5750, 3001, 0x20};
constexpr Table Officers{0x65d18, 0x26c5800, 1851, 0x220};
constexpr Table Units{0x70b00, 0x26c51d8, 501, 0x1f8};
constexpr uint64_t WorldOffset = 0x794b0;
constexpr uint64_t WorldClass = 0x26cbff0;
constexpr size_t PageSize = 4096;

// Force color indices are shared by the banners and minimap marks.
constexpr std::array<uint32_t, 61> ForceColors{
    0x2222e9, 0x357800, 0xca0032, 0x774f0d, 0x160070, 0x585858, 0x72b8c0, 0xe5bd0d,
    0xd6789a, 0x80d974, 0x323232, 0xf76d16, 0xcbb6d7, 0x5a0d42, 0x811c2a, 0x9ac045,
    0xc4437a, 0x7086d0, 0xcce3ab, 0x22938d, 0x582600, 0x403580, 0x9c9c9c, 0x7a6536,
    0x005b9d, 0xad556e, 0xe27070, 0xdcde90, 0xe78c0d, 0xd0b059, 0x91005f, 0x770094,
    0x864216, 0x007150, 0xf69964, 0x00475c, 0x866bb7, 0x00a5c3, 0x00a53c, 0xb83b4f,
    0xedd3aa, 0xe3a3a3, 0x8eb382, 0x42560d, 0xcdcccb, 0xddd400, 0xafa616, 0xab46a7,
    0x929c51, 0xbe8eae, 0x7fa5cb, 0x006fa8, 0xa2730d, 0xbdd9e8, 0x76c7ad, 0xa6ff0d,
    0x71fffb, 0xb4402a, 0xff876f, 0xae86ff, 0xffffff,
};

constexpr std::array<uint32_t, 25> TerrainColors{
    0x87847a, 0x98948a, 0x969286, 0x918f83, 0x898a7e, 0x818478, 0x747a6f, 0x777c73,
    0x8e8d83, 0x83847a, 0x797b72, 0x858279, 0x85847b, 0x465157, 0x3c4850, 0x989284,
    0x999388, 0x8a857b, 0x5b6468, 0x74766e, 0x6c6f68, 0x777a72, 0x293239, 0x293239,
    0x5c6260,
};

constexpr int MapWidth = 612;
constexpr int MapHeight = 704;
constexpr float HexRatio = 1.7320508f;
constexpr float MapWorldWidth = 1.5f * MapSide + .5f;
constexpr float MapWorldHeight = HexRatio * (MapSide + .5f);

struct MapMark {
    uint16_t tile;
    uint8_t force;
    bool gate;
};

struct MapForce {
    uint16_t ruler = 0;
    uint32_t color = 0;
};

using MapPixel = std::array<uint8_t, 4>;

MapPixel Pixel(uint32_t rgb) {
    return {static_cast<uint8_t>(rgb >> 16), static_cast<uint8_t>(rgb >> 8),
            static_cast<uint8_t>(rgb), 255};
}

size_t TileAt(int x, int y) {
    const float world_x = (x + .5f) * MapWorldWidth / MapWidth;
    const float world_y = (y + .5f) * MapWorldHeight / MapHeight;
    const int left = static_cast<int>(std::floor((world_x - 1) / 1.5f));
    float nearest = 100.0f;
    size_t result = 0;
    for (int col = std::max(0, left); col < MapSide && col <= left + 1; ++col) {
        const float stagger = col % 2 ? .5f : 1.0f;
        const int row = std::clamp(static_cast<int>(std::lround(world_y / HexRatio - stagger)),
                                   0, static_cast<int>(MapSide) - 1);
        const float dx = world_x - (1.5f * col + 1);
        const float dy = world_y - HexRatio * (row + stagger);
        const float distance = dx * dx + dy * dy;
        if (distance < nearest) {
            nearest = distance;
            result = row * MapSide + col;
        }
    }
    return result;
}

void PaintMark(std::span<MapPixel> image, MapMark mark, uint32_t color, bool player) {
    const int column = mark.tile % MapSide;
    const int row = mark.tile / MapSide;
    constexpr int outer = 11;
    const int extent = player ? 24 : outer;
    const int cx = std::clamp(static_cast<int>((1.5f * column + 1) * MapWidth / MapWorldWidth),
                              extent, MapWidth - 1 - extent);
    const int cy = std::clamp(static_cast<int>((row + (column % 2 ? .5f : 1.0f)) * HexRatio *
                                               MapHeight / MapWorldHeight),
                              extent, MapHeight - 1 - extent);
    for (int y = std::max(0, cy - extent); y <= std::min(MapHeight - 1, cy + extent); ++y) {
        for (int x = std::max(0, cx - extent); x <= std::min(MapWidth - 1, cx + extent); ++x) {
            const int dx = std::abs(x - cx);
            const int dy = y - cy;
            auto& output = image[y * MapWidth + x];
            if (player) {
                const int radius = dx * dx + dy * dy;
                if (radius >= 21 * 21 && radius <= 24 * 24) output = Pixel(0xe1d8ac);
            }
            const int height = std::abs(dy);
            const bool shape = mark.gate ? height <= outer && 2 * dx <= dy + outer
                                         : height <= outer && dx <= outer;
            if (!shape) continue;
            const bool fill = mark.gate ? dy >= -5 && dy <= 8 && 2 * dx <= dy + 5
                                        : height <= 8 && dx <= 8;
            output = Pixel(fill ? color : 0x161714);
        }
    }
}

template <class Value>
bool ReadAt(const EdenDsmodHostApi& host, uint64_t address, Value& value) {
    return address && host.read_memory(host.userdata, address, &value, sizeof(value));
}

template <class Value>
Value Field(const uint8_t* bytes, size_t offset) {
    Value value;
    std::memcpy(&value, bytes + offset, sizeof(value));
    return value;
}

bool HasType(const EdenDsmodHostApi& host, uint64_t address, uint64_t type) {
    uint64_t vtable = 0;
    return ReadAt(host, address, vtable) && vtable == host.main_base + type;
}

uint64_t TableBase(const EdenDsmodHostApi& host, uint64_t city_table, Table table) {
    const auto slot = city_table + table.offset;
    uint64_t first = 0, second = 0, last = 0;
    if (!ReadAt(host, slot, first) || !HasType(host, first, table.type) ||
        !ReadAt(host, slot + sizeof(first), second) || second != first + table.stride ||
        !ReadAt(host, slot + (table.count - 1) * sizeof(first), last) ||
        last != first + (table.count - 1) * table.stride) {
        return 0;
    }
    return first;
}

template <class Visitor>
bool ReadRecords(const EdenDsmodHostApi& host, uint64_t city_table, Table table, Visitor visit) {
    const auto base = TableBase(host, city_table, table);
    if (!base) return false;
    // Amortize ABI calls during a refresh and bound the render-thread work independently
    // of the number of active units or custom officers.
    std::array<uint8_t, 16 * 1024> buffer;
    const auto batch = buffer.size() / table.stride;
    for (size_t index = 0; index < table.count; index += batch) {
        const auto count = std::min(batch, table.count - index);
        if (!host.read_memory(host.userdata, base + index * table.stride, buffer.data(),
                              count * table.stride)) return false;
        for (size_t i = 0; i < count; ++i) {
            const auto* record = buffer.data() + i * table.stride;
            if (Field<uint64_t>(record, 0) != host.main_base + table.type ||
                !visit(index + i, record)) return false;
        }
    }
    return true;
}

bool ReadMapForces(const EdenDsmodHostApi& host, uint64_t tables, uint64_t& world,
                   uint8_t& player, std::array<MapForce, Forces.count>& forces) {
    if (!ReadAt(host, tables + WorldOffset, world) || !HasType(host, world, WorldClass) ||
        !ReadAt(host, world + 0x36, player) || !player || player >= Forces.count)
        return false;
    return ReadRecords(host, tables, Forces, [&](size_t index, const uint8_t* row) {
        const size_t color = std::min<size_t>(row[0x45], ForceColors.size() - 1);
        forces[index] = {Field<uint16_t>(row, 0x0c), index ? ForceColors[color] : 0xe9e7d8};
        return true;
    });
}

void AppendNamePart(std::string& name, const uint8_t* row, size_t first, size_t end) {
    for (size_t at = first; at < end; at += sizeof(uint16_t)) {
        uint32_t letter = Field<uint16_t>(row, at);
        if (!letter) break;
        if (letter >= 0xd800 && letter <= 0xdbff && at + sizeof(uint16_t) < end) {
            const auto next = Field<uint16_t>(row, at + sizeof(uint16_t));
            if (next >= 0xdc00 && next <= 0xdfff) {
                letter = 0x10000 + ((letter - 0xd800) << 10) + next - 0xdc00;
                at += sizeof(uint16_t);
            }
        }
        if (letter >= 0xd800 && letter <= 0xdfff) letter = 0xfffd;
        if (letter < 0x20) continue;
        if (letter < 0x80) {
            name.push_back(static_cast<char>(letter));
        } else if (letter < 0x800) {
            name.push_back(static_cast<char>(0xc0 | (letter >> 6)));
        } else if (letter < 0x10000) {
            name.push_back(static_cast<char>(0xe0 | (letter >> 12)));
            name.push_back(static_cast<char>(0x80 | ((letter >> 6) & 63)));
        } else {
            name.push_back(static_cast<char>(0xf0 | (letter >> 18)));
            name.push_back(static_cast<char>(0x80 | ((letter >> 12) & 63)));
            name.push_back(static_cast<char>(0x80 | ((letter >> 6) & 63)));
        }
        if (letter >= 0x80) name.push_back(static_cast<char>(0x80 | (letter & 63)));
    }
}

std::optional<FactionTotals> ReadTotals(const EdenDsmodHostApi& host, uint64_t table,
                                        const GameState& state) {
    uint64_t world = 0;
    std::array<uint8_t, 0x38> header{};
    if (!ReadAt(host, table + WorldOffset, world) || !ReadAt(host, world, header) ||
        Field<uint64_t>(header.data(), 0) != host.main_base + WorldClass ||
        Field<uint16_t>(header.data(), 0x30) != state.year || header[0x32] != state.month ||
        header[0x33] < 1 || header[0x33] > 30 || (header[0x33] - 1) / 10 != state.ten_day) {
        return std::nullopt;
    }
    const auto player = header[0x36];
    if (!player || player >= Corps.count) return std::nullopt;

    std::array<bool, Corps.count> owned_corps{};
    if (!ReadRecords(host, table, Corps, [&](size_t index, const uint8_t* row) {
            owned_corps[index] = index != 0 && row[0x0c] == player;
            return true;
        })) return std::nullopt;

    const auto belongs = [&](unsigned corps) {
        return corps < owned_corps.size() && owned_corps[corps];
    };
    FactionTotals totals;
    const auto add_base = [&](size_t index, const uint8_t* row) {
        if (Field<uint16_t>(row, 0x0c) != index) return false;
        if (!index || !belongs(Field<uint16_t>(row, 0x2c))) return true;
        totals.gold += Field<uint32_t>(row, 0x30);
        totals.food += Field<uint32_t>(row, 0x34);
        totals.troops += Field<uint32_t>(row, 0x38);
        return true;
    };
    if (!ReadRecords(host, table, Cities, add_base) || !ReadRecords(host, table, Gates, add_base)) {
        return std::nullopt;
    }

    std::array<uint16_t, Officers.count> serving{};
    size_t rulers = 0;
    if (!ReadRecords(host, table, Officers, [&](size_t, const uint8_t* row) {
            const auto id = Field<uint16_t>(row, 0x0c);
            const auto status = row[0x11a];
            if (id && status >= 1 && status <= 4 && belongs(Field<uint16_t>(row, 0x114))) {
                serving[totals.officers++] = id;
                if (status == 1) ++rulers;
            }
            return true;
        }) || rulers != 1) return std::nullopt;
    const auto roster = std::span(serving).first(totals.officers);

    if (!ReadRecords(host, table, Units, [&](size_t, const uint8_t* row) {
            const auto kind = Field<uint16_t>(row, 0x0c);
            if ((kind == 1 || kind == 2) &&
                std::ranges::find(roster, Field<uint16_t>(row, 0x0e)) != roster.end()) {
                totals.troops += Field<uint16_t>(row, 0x12);
            }
            return true;
        })) return std::nullopt;

    uint64_t current_world = 0;
    std::array<uint8_t, 0x38> current{};
    if (!ReadAt(host, table + WorldOffset, current_world) || current_world != world ||
        !ReadAt(host, world, current) || Field<uint64_t>(current.data(), 0) != host.main_base + WorldClass ||
        Field<uint32_t>(current.data(), 0x30) != Field<uint32_t>(header.data(), 0x30) ||
        current[0x36] != player) return std::nullopt;
    return totals;
}

} // namespace

std::optional<std::vector<FactionLegendEntry>> ReadFactionLegend(
    const EdenDsmodHostApi& host, uint64_t tables) {
    uint64_t world = 0;
    uint8_t player = 0;
    std::array<MapForce, Forces.count> forces{};
    if (!tables || !ReadMapForces(host, tables, world, player, forces)) return std::nullopt;

    std::array<uint8_t, Corps.count> corps_force{};
    if (!ReadRecords(host, tables, Corps, [&](size_t index, const uint8_t* row) {
            corps_force[index] = row[0x0c];
            return true;
        })) return std::nullopt;

    std::array<std::string, Forces.count> names;
    if (!ReadRecords(host, tables, Officers, [&](size_t, const uint8_t* row) {
            if (row[0x11a] != 1) return true;
            const auto corps = Field<uint16_t>(row, 0x114);
            if (!corps || corps >= corps_force.size()) return true;
            const auto force = corps_force[corps];
            if (!force || force >= forces.size() || !forces[force].ruler ||
                forces[force].ruler != Field<uint16_t>(row, 0x0c)) return true;
            AppendNamePart(names[force], row, 0x0e, 0x20);
            AppendNamePart(names[force], row, 0x20, 0x32);
            return true;
        })) return std::nullopt;

    uint64_t current_world = 0;
    if (names[player].empty() || !ReadAt(host, tables + WorldOffset, current_world) ||
        current_world != world) return std::nullopt;

    std::vector<FactionLegendEntry> entries;
    entries.push_back({std::move(names[player]), forces[player].color, true});
    for (size_t force = 1; force < forces.size(); ++force) {
        if (force == player || names[force].empty()) continue;
        entries.push_back({std::move(names[force]), forces[force].color, false});
    }
    return entries;
}

EdenDsmodBool LoadFactionMap(const EdenDsmodHostApi& host, uint64_t tables,
                            void* receiver, EdenDsmodImageSink sink) {
    if (!tables || !sink) return EDEN_DSMOD_FALSE;
    uint64_t world = 0;
    uint8_t player = 0;
    std::array<MapForce, Forces.count> forces{};
    if (!ReadMapForces(host, tables, world, player, forces)) return EDEN_DSMOD_FALSE;

    std::vector<uint8_t> terrain(Tiles.count);
    if (!ReadRecords(host, tables, Tiles, [&](size_t index, const uint8_t* row) {
            const auto type = Field<uint16_t>(row, 0x0c);
            if (type >= TerrainColors.size()) return false;
            terrain[index] = static_cast<uint8_t>(type);
            return true;
        })) return EDEN_DSMOD_FALSE;

    std::vector<MapMark> marks;
    marks.reserve(Cities.count + Gates.count);
    if (!ReadRecords(host, tables, Buildings, [&](size_t index, const uint8_t* row) {
            const auto tile = Field<uint16_t>(row, 0x0c);
            const auto kind = row[0x0e];
            const auto force = row[0x0f];
            const bool city = kind == 1 && index > 0 && index <= LastCity;
            const bool gate = kind == 2 && index >= FirstGate && index <= LastGate;
            if ((city || gate) && tile < terrain.size() && force < forces.size())
                marks.push_back({tile, force, gate});
            return true;
        }) || marks.empty()) return EDEN_DSMOD_FALSE;

    uint64_t current_world = 0;
    if (!ReadAt(host, tables + WorldOffset, current_world) || world != current_world)
        return EDEN_DSMOD_FALSE;
    std::vector<MapPixel> pixels(MapWidth * MapHeight);
    for (int y = 0; y < MapHeight; ++y) {
        for (int x = 0; x < MapWidth; ++x) {
            pixels[y * MapWidth + x] = Pixel(TerrainColors[terrain[TileAt(x, y)]]);
        }
    }
    for (const auto mark : marks) {
        if (mark.force == player && !mark.gate) continue;
        PaintMark(pixels, mark, forces[mark.force].color, false);
    }
    for (const auto mark : marks) {
        if (mark.force == player && !mark.gate) PaintMark(pixels, mark, forces[mark.force].color, true);
    }
    sink(receiver, MapWidth, MapHeight, reinterpret_cast<const uint8_t*>(pixels.data()),
         pixels.size() * sizeof(MapPixel));
    return EDEN_DSMOD_TRUE;
}

bool FactionData::LocateTables(const EdenDsmodHostApi& host) {
    const auto tick = host.get_tick(host.userdata);
    if (tick < next_scan_) return false;
    const auto start = host.get_heap_begin(host.userdata);
    const auto end = host.get_heap_end(host.userdata);
    if (!start || end <= start) return false;
    const auto limit = std::min<uint64_t>(end - start, 64 * 1024 * 1024);
    for (unsigned pages = 0; pages < 128 && scan_offset_ < limit; ++pages) {
        const auto address = start + scan_offset_;
        const auto count = std::min(limit - scan_offset_, PageSize - address % PageSize);
        scan_offset_ += count;
        const auto* page = host.get_read_pointer(host.userdata, address, count);
        if (!page) continue;
        const auto alignment = (sizeof(uint64_t) - address % sizeof(uint64_t)) % sizeof(uint64_t);
        for (size_t offset = alignment; offset + 2 * sizeof(uint64_t) <= count; offset += sizeof(uint64_t)) {
            const auto first = Field<uint64_t>(page, offset);
            if (first < start || first > UINT64_MAX - Cities.stride ||
                Field<uint64_t>(page, offset + sizeof(uint64_t)) != first + Cities.stride) continue;
            const auto candidate = address + offset;
            uint64_t world = 0;
            if (TableBase(host, candidate, Cities) && TableBase(host, candidate, Officers) &&
                ReadAt(host, candidate + WorldOffset, world) && HasType(host, world, WorldClass)) {
                city_table_ = candidate;
                return true;
            }
            // Once inside the sequence, subsequent slots cannot be its first entry.
            uint16_t city_id = 0;
            if (offset == alignment && HasType(host, first, Cities.type) &&
                ReadAt(host, first + 0x0c, city_id) && city_id > 0 && city_id < Cities.count &&
                candidate - city_id * sizeof(uint64_t) >= start) {
                const auto previous_page = candidate - city_id * sizeof(uint64_t);
                if (TableBase(host, previous_page, Cities) && TableBase(host, previous_page, Officers) &&
                    ReadAt(host, previous_page + WorldOffset, world) && HasType(host, world, WorldClass)) {
                    city_table_ = previous_page;
                    return true;
                }
            }
        }
    }
    if (scan_offset_ >= limit) {
        scan_offset_ = 0;
        next_scan_ = tick + 120;
    }
    return false;
}

void FactionData::Read(const EdenDsmodHostApi& host, GameState& state) {
    if (state.year <= 0 || (!city_table_ && !LocateTables(host))) return;
    const int date = state.year * 100 + state.month * 3 + state.ten_day;
    const auto tick = host.get_tick(host.userdata);
    if (date != date_) {
        totals_.reset();
        next_sample_ = 0;
    }
    if (date != date_ || state.orders != orders_ || tick >= next_sample_) {
        date_ = date;
        orders_ = state.orders;
        const auto totals = ReadTotals(host, city_table_, state);
        if (totals) {
            totals_ = totals;
            last_good_ = tick;
        } else if (tick - last_good_ > 90) {
            totals_.reset();
        }
        next_sample_ = tick + 30;
    }
    state.faction = totals_;
}

void FactionData::Reset() {
    *this = {};
}

} // namespace san14
