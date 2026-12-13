#pragma once
#include <algorithm>
#include <cstdint>

// Logical Commodiesel accounting is separate from host-only cooperative preemption.
constexpr int kTurboMin = 1;
constexpr int kTurboMax = 600; // highest verified setting, actual CRDG max unknown
constexpr int kTurboDefault = 20; // preserve original standalone default
constexpr std::uint64_t kHostSliceNs = 1'000'000; // round-robin host quantum, not a guest limit
constexpr std::uint64_t kHostEventIntervalNs = 16'000'000; // host-only event pump, not a guest timeout
constexpr unsigned kInterruptSampleMask = 255; // sample the clock every 256 VM safepoints
constexpr int EffectiveTurbo(int selected, bool fullspeed) { return fullspeed ? kTurboMax : selected; }
constexpr std::int64_t TurboBudget(int turbo) { return std::int64_t(turbo) * 1000; }

struct CpuSchedule {
    std::int64_t gross = 0;
    std::int64_t credit = 0;
    std::uint64_t slice_start_ns = 0;
    std::uint64_t next_tick = 0;
    bool host_preempted = false;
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
    void begin_slice(std::uint64_t now) { slice_start_ns = now; host_preempted = false; }
    bool time_exhausted(std::uint64_t now) const {
        return now - slice_start_ns >= kHostSliceNs;
    }
    void host_yield() { host_preempted = true; } // never reset gross/credit here
    void finish_resume(std::uint64_t tick) {
        // Budget yields, explicit waits and device yields resume next tick.
        // Host-only preemption remains eligible in the current tick.
        if (!host_preempted) next_tick = tick + 1;
    }
    void suspend_until(std::uint64_t now, std::uint64_t duration, bool elapsed) {
        waiting = true;
        wake_ns = now + duration;
        wait_start_ns = now;
        return_elapsed = elapsed;
    }
    bool ready(std::uint64_t now, std::uint64_t tick) const {
        return tick >= next_tick && (!waiting || now >= wake_ns);
    }
};
