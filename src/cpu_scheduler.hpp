#pragma once
#include <algorithm>
#include <cstdint>

// Scheduler timing and host fairness constants.
constexpr int kTurboMin = 1;
constexpr int kTurboMax = 600; // highest verified accepted setting
constexpr int kTurboDefault = 20;
constexpr int kSchedulerHz = 60;
constexpr std::uint64_t kHostSliceNs = 1'000'000; // host fairness only
constexpr std::uint64_t kHostEventIntervalNs = 16'000'000;
constexpr unsigned kInterruptSampleMask = 255;
constexpr std::uint64_t kPaceBatchPs = 500'000'000; // 500 us of estimated work
constexpr std::uint64_t kPaceMaxDebtPs = 60'000'000'000'000ULL; // 60s cap for a huge non-yieldable callback
constexpr std::int64_t TurboBudget(int turbo) { return std::int64_t(turbo) * 1000; }

// Approximate fit to sustained simple native-callback loops at Turbo 60:
// 60,000 * 60 * 35/8 = 15.75M entries/s. NOT a reverse-engineered VM rule.
// Other workloads (notably unrolled callbacks) do not fit this simple model.
constexpr std::int64_t kChargeScale = 35;
constexpr std::int64_t kNativeCharge = 8;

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

    // Physical execution pacing. This is not a logical Turbo charge.
    // Do not discard cost at host fairness yields, and never change guest time.
    std::uint64_t pace_origin_ns = 0;
    std::uint64_t pace_work_ps = 0;
    std::uint64_t pace_wake_ns = 0;
    std::uint64_t last_resume_tick = 0;
    bool add_work(std::uint64_t ps) {
        pace_work_ps += std::min(ps,kPaceMaxDebtPs-pace_work_ps);
        return pace_work_ps>=kPaceBatchPs;
    }
    bool pace_pending()const{return pace_work_ps>=kPaceBatchPs;}
    bool settle_pace(std::uint64_t now) {
        if(!pace_origin_ns)pace_origin_ns=now;
        const auto target=pace_origin_ns+pace_work_ps/1000;
        pace_work_ps%=1000;
        // If host is already slower than the estimate, no artificial delay.
        if(target<=now){
            // Absorb normal sub-millisecond host timer oversleep, without
            // granting an unlimited burst to a slow or paused host.
            pace_origin_ns=std::max(target,now>250'000?now-250'000:0);
            pace_wake_ns=0;return false;
        }
        pace_origin_ns=target;
        pace_wake_ns=target;
        return true;
    }
    std::uint64_t pacing_deadline(std::uint64_t now,std::uint64_t tick)const{
        return tick>=next_tick&&(!waiting||now>=wake_ns)?pace_wake_ns:0;
    }

    std::int64_t gross_units() const { return gross_scaled / kChargeScale; }
    bool exhausted(int turbo) const {
        return gross_scaled >= (TurboBudget(turbo) + credit) * kChargeScale;
    }
    bool charge(int turbo, bool native = false) {
        gross_scaled += native ? kNativeCharge : kChargeScale;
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
    void begin_slice(std::uint64_t now,std::uint64_t tick=0,bool independentPacing=false) {
        // A physical pacing/host-fairness preemption can straddle frame
        // boundaries. Expire the unused logical allocation in that case,
        // otherwise a slow operation would pay both a physical wait AND a
        // full later frame wait for the earlier frame's loop count.
        // Explicit wait() credit and native overshoot retain their existing rules.
        if(independentPacing&&host_preempted&&!pending_yield&&last_resume_tick!=tick)reset_budget();
        last_resume_tick=tick;
        slice_start_ns = now; host_preempted = false;
        // Late timer wakeups are allowed to absorb the next small batch,
        // but long idle gaps never grant a large catch-up burst.
        if(!pace_origin_ns||(!pace_work_ps&&now>pace_origin_ns+1'000'000))pace_origin_ns=now;
        pace_wake_ns=0;
    }
    bool time_exhausted(std::uint64_t now) const { return now - slice_start_ns >= kHostSliceNs; }
    void host_yield() { host_preempted = true; }
    void finish_resume(std::uint64_t tick) {
        if(!host_preempted){
            next_tick=tick+1;
            // The ordinary guest tick wait already accounts for this partial
            // batch. Any future settled deadline is kept in pace_wake_ns.
            pace_origin_ns=pace_wake_ns;pace_work_ps=0;
        }
    }
    void suspend_until(std::uint64_t now, std::uint64_t duration, bool elapsed) {
        waiting = true; wake_ns = now + duration; wait_start_ns = now; return_elapsed = elapsed;
    }
    bool ready(std::uint64_t now, std::uint64_t tick) const {
        return tick >= next_tick && (!waiting || now >= wake_ns) && now>=pace_wake_ns;
    }
};
