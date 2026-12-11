#pragma once

#include "dsmod_module_abi.h"

#include <algorithm>
#include <array>
#include <cstddef>

namespace san14 {

class HeapScan {
public:
    static constexpr uint64_t PageSize = 4096;

    template <class Visitor>
    uint64_t Find(const EdenDsmodHostApi& host, uint64_t nearby, Visitor visit) {
        const auto begin = host.get_heap_begin(host.userdata);
        const auto end = host.get_heap_end(host.userdata);
        if (!begin || end <= begin) return 0;

        const auto tick = host.get_tick(host.userdata);
        const bool has_hint = begin <= nearby && nearby < end;
        if (begin != begin_ || end != end_ || (has_hint && !used_hint_) ||
            (window_ == windows_.size() && tick >= retry_at_)) {
            const auto center = has_hint ? nearby : begin;
            const auto around = center - std::min(center - begin, PriorityBytes / 2);
            const auto first = std::max(begin, around & ~(PageSize - 1));
            const auto last = first + std::min(PriorityBytes, end - first);
            // Try the live object's neighbourhood first, then cover every remaining heap page.
            windows_ = {{{first, last}, {begin, first}, {last, end}}};
            begin_ = begin;
            end_ = end;
            window_ = 0;
            address_ = first;
            used_hint_ = has_hint;
        }

        for (unsigned pages = 0; pages < PagesPerSample && window_ < windows_.size();) {
            const auto limit = windows_[window_].end;
            if (address_ == limit) {
                ++window_;
                if (window_ < windows_.size()) address_ = windows_[window_].begin;
                else retry_at_ = tick + 120;
                continue;
            }
            const auto address = address_;
            const auto size = std::min(limit - address, PageSize - address % PageSize);
            address_ += size;
            ++pages;
            const auto* page = host.get_read_pointer(host.userdata, address, size);
            if (page) {
                if (const auto match = visit(begin, address, page, size)) return match;
            }
        }
        return 0;
    }

private:
    static constexpr uint64_t PriorityBytes = 64 * 1024 * 1024;
    static constexpr unsigned PagesPerSample = 128;
    struct Range { uint64_t begin = 0, end = 0; };
    std::array<Range, 3> windows_{};
    uint64_t begin_ = 0;
    uint64_t end_ = 0;
    uint64_t address_ = 0;
    uint64_t retry_at_ = 0;
    size_t window_ = 0;
    bool used_hint_ = false;
};

} // namespace san14
