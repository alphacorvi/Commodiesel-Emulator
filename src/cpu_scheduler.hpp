#pragma once
#include <algorithm>
#include <cstdint>

// Skill2.md and real-hardware measurements, December 2026.
constexpr int kTurboMin = 1;
constexpr int kTurboMax = 600; // highest verified accepted setting
constexpr int kTurboDefault = 20;
constexpr int kSchedulerHz = 60;
constexpr std::uint64_t kHostSliceNs = 1'000'000; // host fairness only
constexpr std::uint64_t kHostEventIntervalNs = 16'000'000;
constexpr unsigned kInterruptSampleMask = 255;
constexpr std::uint64_t kNativeWatchdogNs = 250'000'000; // LOCAL safety policy; not a measured device constant
constexpr std::int64_t TurboBudget(int turbo) { return std::int64_t(turbo) * 1000; }

// Approximate fit to sustained simple native-callback loops at Turbo 60:
// 60,000 * 60 * 35/8 = 15.75M entries/s. NOT a reverse-engineered VM rule.
// Other workloads (notably unrolled callbacks) do not fit this simple model.
// Strict mode is available for comparison; it counts all entries equally.
constexpr std::int64_t kChargeScale = 35;
constexpr std::int64_t kApproxNativeCharge = 8;

struct CpuSchedule {
    // Fixed-point accounting in 1/35 logical units, preserving fractions.
    std::int64_t gross_scaled = 0;
    std::int64_t credit = 0; // ordinary logical units
    std::uint64_t slice_start_ns = 0;
    std::uint64_t next_tick = 0;
    bool host_preempted = false;
    std::uint64_t wake_ns = 0;
    std::uint64_t wait_start_ns = 0;
    bool waiting = false;
    bool return_elapsed = false;
    bool pending_yield = false;

    std::int64_t gross_units() const { return gross_scaled / kChargeScale; }
    bool exhausted(int turbo) const {
        return gross_scaled >= (TurboBudget(turbo) + credit) * kChargeScale;
    }
    bool charge(int turbo, bool native = false, bool approximate = true) {
        gross_scaled += native && approximate ? kApproxNativeCharge : kChargeScale;
        return exhausted(turbo);
    }
    void reset_budget() { gross_scaled = credit = 0; pending_yield = false; }
    void consume_budget(int turbo) {
        // Retain native overshoot rather than gifting unlimited work when a
        // callback finishes. Exact mixed callback/wait behavior is unverified.
        gross_scaled = std::max<std::int64_t>(0, gross_scaled - (TurboBudget(turbo) + credit) * kChargeScale);
        credit = 0;
        pending_yield = exhausted(turbo);
    }
    void grant_wait_credit(int turbo) {
        // Absolute credit, not additive. Measured for ordinary work below B.
        credit = std::min(TurboBudget(turbo), (gross_units() / 256 + 1) * 256);
    }
    void begin_slice(std::uint64_t now) { slice_start_ns = now; host_preempted = false; }
    bool time_exhausted(std::uint64_t now) const { return now - slice_start_ns >= kHostSliceNs; }
    void host_yield() { host_preempted = true; }
    void finish_resume(std::uint64_t tick) { if (!host_preempted) next_tick = tick + 1; }
    void suspend_until(std::uint64_t now, std::uint64_t duration, bool elapsed) {
        waiting = true; wake_ns = now + duration; wait_start_ns = now; return_elapsed = elapsed;
    }
    bool ready(std::uint64_t now, std::uint64_t tick) const {
        return tick >= next_tick && (!waiting || now >= wake_ns);
    }
};

// Keep watchdog state independent of Turbo and of logical budget accounting.
// The VM samples this at safepoints; native C routines without safepoints
// cannot be interrupted by it.
struct NativeWatchdog {
    std::uint64_t start_ns = 0;
    bool active = false;
    void reset() { active = false; start_ns = 0; }
    bool observe(std::uint64_t now, bool nonyieldable) {
        if (!nonyieldable) { reset(); return false; }
        if (!active) { active = true; start_ns = now; return false; }
        return now - start_ns >= kNativeWatchdogNs;
    }
};
