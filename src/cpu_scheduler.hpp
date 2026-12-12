#pragma once
#include <algorithm>
#include <cstdint>

// Experimental Commodiesel model: logical per-thread accounting. The 5ms
// execution slice is a provisional policy, not a verified CRDG implementation.
constexpr int kTurboMin = 1;
constexpr int kTurboMax = 600; // highest verified setting, actual CRDG max unknown
constexpr int kTurboDefault = 20; // preserve original standalone default
constexpr std::uint64_t kSliceNs = 5'000'000;
constexpr std::int64_t TurboBudget(int turbo) { return std::int64_t(turbo) * 1000; }

struct CpuSchedule {
    std::int64_t gross = 0;
    std::int64_t credit = 0;
    std::uint64_t slice_start_ns = 0;
    std::uint64_t wake_ns = 0;
    std::uint64_t wait_start_ns = 0;
    bool waiting = false;
    bool return_elapsed = false;
    bool pending_yield = false;

    bool charge(int turbo) {
        ++gross;
        return gross - credit >= TurboBudget(turbo);
    }
    void reset_budget() { gross = credit = 0; pending_yield = false; }
    void grant_wait_credit(int turbo) {
        // Absolute credit, not additive. Repeated waits at the same gross
        // checkpoint leave the credit unchanged. Clamp beyond tested range.
        credit = std::min(TurboBudget(turbo), (gross / 256 + 1) * 256);
    }
    void begin_slice(std::uint64_t now) { slice_start_ns = now; }
    bool time_exhausted(std::uint64_t now) const {
        return now - slice_start_ns >= kSliceNs;
    }
    void suspend_until(std::uint64_t now, std::uint64_t duration, bool elapsed) {
        waiting = true;
        wake_ns = now + duration;
        wait_start_ns = now;
        return_elapsed = elapsed;
    }
    bool ready(std::uint64_t now) const { return !waiting || now >= wake_ns; }
};
