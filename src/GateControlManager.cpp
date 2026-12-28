// SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
// SPDX-FileCopyrightText: (c) 2026 norxs Technology LLC <contact@norxs.com>
/**
 * =====================================================================================
 * @file        GateControlManager.cpp
 * @brief       Implementation of the schedule checks and the delay bounds.
 * @project     Deterministic TSN Zonal Backbone
 * @standards   AUTOSAR C++14, IEEE 802.1Q (scheduled traffic)
 * @author      norxs-lab
 * @copyright   (c) 2026 norxs Technology LLC. All rights reserved.
 * =====================================================================================
 */

#include "norxs/tsn/GateControlManager.hpp"

namespace norxs {
namespace tsn {

namespace {

constexpr u64 kPpm = 1000000ULL;

/// A bound above this value counts as none. It keeps all products below 2^64.
constexpr u64 kLargestBoundNs = kNsPerSecond;

constexpr u32 kMinLinkMbps = 10U;
constexpr u32 kMaxLinkMbps = 100000U;

constexpr u64 kSafeCycleNs = 1000000ULL;

constexpr GateMask MaskOf(u8 trafficClass) noexcept
{
    return static_cast<GateMask>(1U << trafficClass);
}

constexpr u64 DivideUp(u64 value, u64 divisor) noexcept
{
    return (value + (divisor - 1ULL)) / divisor;
}

/// Time that a number of bytes occupies the link.
constexpr u64 LinkTimeNs(u64 bytes, u32 linkMbps) noexcept
{
    return DivideUp(bytes * 8000ULL, linkMbps);
}

u64 FrameTimeNs(const TrafficEnvelope& traffic, u32 linkMbps) noexcept
{
    const u32 bytes = (traffic.maxFrameBytes != 0U) ? traffic.maxFrameBytes : kMaxFrameBytes;
    return LinkTimeNs(bytes, linkMbps);
}

constexpr u64 RatePpm(u32 rateKbps, u32 linkMbps) noexcept
{
    return DivideUp(static_cast<u64>(rateKbps) * 1000ULL, linkMbps);
}

/// Link time of a share during an interval.
constexpr u64 ShareNs(u64 ratePpm, u64 intervalNs) noexcept
{
    return DivideUp(ratePpm * intervalNs, kPpm);
}

constexpr u64 Larger(u64 a, u64 b) noexcept { return (a > b) ? a : b; }
constexpr u64 Smaller(u64 a, u64 b) noexcept { return (a < b) ? a : b; }

Status CheckTraffic(const PortConfig& config) noexcept
{
    if ((config.linkMbps < kMinLinkMbps) || (config.linkMbps > kMaxLinkMbps))
    {
        return Status::Err(ErrorCode::kInvalidArgument);
    }
    for (const TrafficEnvelope& traffic : config.traffic)
    {
        const bool tooLarge = (traffic.maxFrameBytes > kMaxFrameBytes)
                              || (LinkTimeNs(traffic.burstBytes, config.linkMbps) > kNsPerSecond)
                              || (RatePpm(traffic.rateKbps, config.linkMbps) > kPpm);
        // A burst smaller than a frame would contradict itself.
        const bool inconsistent =
            (traffic.burstBytes != 0U)
            && ((traffic.maxFrameBytes == 0U) || (traffic.burstBytes < traffic.maxFrameBytes));
        const bool unknown = (traffic.deadlineNs != 0ULL) && (traffic.burstBytes == 0U);
        if (tooLarge || inconsistent || unknown)
        {
            return Status::Err(ErrorCode::kInvalidArgument);
        }
    }
    // The safety class needs a declared traffic and a deadline.
    return (config.traffic[kSafetyClass].deadlineNs != 0ULL)
               ? Status::Ok()
               : Status::Err(ErrorCode::kInvalidArgument);
}

/// Time from one instant to a later one in ns. False if it does not fit or is negative.
bool SpanNs(const PtpTimestamp& from, const PtpTimestamp& to, u64& span) noexcept
{
    constexpr u64 kMaxSeconds = 10000000000ULL;
    const bool later = (to.seconds > from.seconds)
                       || ((to.seconds == from.seconds) && (to.nanoseconds >= from.nanoseconds));
    if ((!later) || ((to.seconds - from.seconds) > kMaxSeconds))
    {
        return false;
    }
    span = (((to.seconds - from.seconds) * kNsPerSecond) + to.nanoseconds) - from.nanoseconds;
    return true;
}

PtpTimestamp Add(const PtpTimestamp& time, u64 ns) noexcept
{
    const u64 nanoseconds = time.nanoseconds + (ns % kNsPerSecond);
    return PtpTimestamp { time.seconds + (ns / kNsPerSecond) + (nanoseconds / kNsPerSecond),
                          static_cast<u32>(nanoseconds % kNsPerSecond) };
}

/// Do both base times select the same phase of the cycle?
bool SamePhase(const PtpTimestamp& a, const PtpTimestamp& b, u64 cycleNs) noexcept
{
    u64 span = 0ULL;
    return (SpanNs(a, b, span) || SpanNs(b, a, span)) && ((span % cycleNs) == 0ULL);
}

} // namespace

// ─── Delay bounds ────────────────────────────────────────────────────────────

void DelayAnalysis::Compute(const PortConfig& config, DelayBounds& bounds) noexcept
{
    cycleNs_ = config.schedule.cycleTimeNs;
    bounds.fill(kNoBound);
    // The bound of a class needs the bounds of the higher ones.
    for (u8 step = 0U; step < kTrafficClasses; ++step)
    {
        const u8 trafficClass = static_cast<u8>((kTrafficClasses - 1U) - step);
        CollectWindows(config, trafficClass);
        const u64 bound      = BoundOfClass(config, trafficClass, bounds);
        bounds[trafficClass] = (bound <= kLargestBoundNs) ? bound : kNoBound;
    }
}

void DelayAnalysis::CollectWindows(const PortConfig& config, u8 trafficClass) noexcept
{
    count_        = 0U;
    u64  position = 0ULL;
    bool open     = false;
    for (std::size_t i = 0U; i < config.schedule.entryCount; ++i)
    {
        const GclEntry& entry   = config.schedule.gcl[i];
        const bool      wasOpen = open;
        open                    = (entry.gates & MaskOf(trafficClass)) != 0U;
        if (open && !wasOpen)
        {
            windows_[count_] = Window { position, 0ULL, 0ULL, 0U };
            ++count_;
        }
        if (open)
        {
            Window& window = windows_[count_ - 1U];
            window.lengthNs += entry.intervalNs;
            window.gates = static_cast<GateMask>(window.gates | entry.gates);
        }
        position += entry.intervalNs;
    }
    // A window at the end of the cycle continues at its beginning.
    if (open && (count_ > 1U) && (windows_[0U].startNs == 0ULL))
    {
        Window& last = windows_[count_ - 1U];
        last.lengthNs += windows_[0U].lengthNs;
        last.gates   = static_cast<GateMask>(last.gates | windows_[0U].gates);
        windows_[0U] = last;
        --count_;
    }
    for (std::size_t i = 0U; i < count_; ++i)
    {
        for (u8 lower = 0U; lower < trafficClass; ++lower)
        {
            if ((windows_[i].gates & MaskOf(lower)) != 0U)
            {
                const u64 frameNs      = FrameTimeNs(config.traffic[lower], config.linkMbps);
                windows_[i].blockingNs = Larger(windows_[i].blockingNs, frameNs);
            }
        }
    }
}

u64 DelayAnalysis::GapAfter(std::size_t index) const noexcept
{
    const Window& window = windows_[index];
    const Window& next   = windows_[(index + 1U) % count_];
    const u64     end    = (window.startNs + window.lengthNs) % cycleNs_;
    // With a single window that covers the cycle, the gap is 0.
    return ((next.startNs + cycleNs_) - end) % cycleNs_;
}

bool DelayAnalysis::HigherTraffic(const PortConfig& config, u8 trafficClass,
                                  const DelayBounds& bounds, Demand& demand) const noexcept
{
    GateMask gates = 0U;
    for (std::size_t i = 0U; i < count_; ++i)
    {
        gates = static_cast<GateMask>(gates | windows_[i].gates);
    }
    demand = Demand { 0ULL, 0ULL };
    for (u8 higher = static_cast<u8>(trafficClass + 1U); higher < kTrafficClasses; ++higher)
    {
        if ((gates & MaskOf(higher)) != 0U)
        {
            // A class with unknown traffic has no bound either.
            if (bounds[higher] == kNoBound)
            {
                return false;
            }
            const TrafficEnvelope& traffic = config.traffic[higher];
            // What is sent during an interval has arrived in it or at most the delay bound
            // before.
            const u64 rate = RatePpm(traffic.rateKbps, config.linkMbps);
            demand.ratePpm += rate;
            demand.fixedNs +=
                LinkTimeNs(traffic.burstBytes, config.linkMbps) + ShareNs(rate, bounds[higher]);
        }
    }
    return true;
}

u64 DelayAnalysis::BoundOfClass(const PortConfig& config, u8 trafficClass,
                                const DelayBounds& bounds) const noexcept
{
    const TrafficEnvelope& traffic = config.traffic[trafficClass];
    Demand                 higher {};
    if ((count_ == 0U) || (traffic.burstBytes == 0U)
        || (!HigherTraffic(config, trafficClass, bounds, higher)))
    {
        return kNoBound;
    }
    const Demand own { LinkTimeNs(traffic.burstBytes, config.linkMbps),
                       RatePpm(traffic.rateKbps, config.linkMbps) };
    const u64    frameNs = FrameTimeNs(traffic, config.linkMbps);
    return Smaller(BoundWithinWindow(own, higher, frameNs), BoundFromRate(own, higher, frameNs));
}

/// Case 1: every window is long enough for all traffic since the window before it.
u64 DelayAnalysis::BoundWithinWindow(const Demand& own, const Demand& higher,
                                     u64 frameNs) const noexcept
{
    u64 bound = 0ULL;
    for (std::size_t i = 0U; i < count_; ++i)
    {
        const Window& window   = windows_[i];
        const Window& next     = windows_[(i + 1U) % count_];
        const u64     gap      = GapAfter(i);
        const u64     interval = window.lengthNs + gap + next.lengthNs;
        const u64     demand   = own.fixedNs + higher.fixedNs + ShareNs(higher.ratePpm, interval);
        if ((next.blockingNs + demand + ShareNs(own.ratePpm, interval)) > next.lengthNs)
        {
            return kNoBound;
        }
        // The end of a window can be too short for a frame behind a blocking one.
        const u64 unusable = Smaller(window.lengthNs, window.blockingNs + frameNs);
        bound              = Larger(bound, unusable + gap + next.blockingNs + demand);
    }
    return bound;
}

/// Case 2: guaranteed rate after a latency, for traffic that needs several windows.
u64 DelayAnalysis::BoundFromRate(const Demand& own, const Demand& higher,
                                 u64 frameNs) const noexcept
{
    u64 ratePpm   = kPpm;
    u64 latencyNs = windows_[0U].blockingNs;
    if (windows_[0U].lengthNs != cycleNs_)
    {
        const auto usable = [frameNs](const Window& window) noexcept
        {
            const u64 lost = window.blockingNs + frameNs;
            return (window.lengthNs > lost) ? (window.lengthNs - lost) : 0ULL;
        };
        u64 perCycle = 0ULL;
        for (std::size_t i = 0U; i < count_; ++i)
        {
            perCycle += usable(windows_[i]);
        }
        if (perCycle == 0ULL)
        {
            return kNoBound;
        }
        ratePpm   = (perCycle * kPpm) / cycleNs_;
        latencyNs = 0ULL;
        // The latency is the largest lag behind the guaranteed rate, seen from the end of
        // each window.
        for (std::size_t first = 0U; first < count_; ++first)
        {
            u64 elapsed = Smaller(windows_[first].lengthNs, windows_[first].blockingNs + frameNs)
                          + GapAfter(first);
            u64 served  = 0ULL;
            for (std::size_t step = 1U; step <= count_; ++step)
            {
                const std::size_t index    = (first + step) % count_;
                const u64         start    = elapsed + windows_[index].blockingNs;
                const u64         expected = (served * cycleNs_) / perCycle;
                latencyNs = Larger(latencyNs, (start > expected) ? (start - expected) : 0ULL);
                served += usable(windows_[index]);
                elapsed += windows_[index].lengthNs + GapAfter(index);
            }
        }
    }
    if ((own.ratePpm + higher.ratePpm) >= ratePpm)
    {
        return kNoBound;
    }
    const u64 work = ((own.fixedNs + higher.fixedNs) * kPpm) + (ratePpm * latencyNs);
    return DivideUp(work, ratePpm - higher.ratePpm);
}

// ─── Checks of a schedule ────────────────────────────────────────────────────

Status GateControlManager::CheckStructure(const ScheduleParams& schedule) noexcept
{
    if (schedule.entryCount == 0U)
    {
        return Status::Err(ErrorCode::kGclEmpty);
    }
    if (schedule.entryCount > kMaxGclEntries)
    {
        return Status::Err(ErrorCode::kGclTooManyEntries);
    }
    if (schedule.cycleTimeNs < kMinCycleTimeNs)
    {
        return Status::Err(ErrorCode::kCycleTimeTooShort);
    }
    if (schedule.cycleTimeNs > kMaxCycleTimeNs)
    {
        return Status::Err(ErrorCode::kCycleTimeTooLong);
    }
    if (!IsValid(schedule.baseTime))
    {
        return Status::Err(ErrorCode::kInvalidArgument);
    }
    u64 sum = 0ULL;
    for (std::size_t i = 0U; i < schedule.entryCount; ++i)
    {
        if (schedule.gcl[i].intervalNs == 0U)
        {
            return Status::Err(ErrorCode::kZeroIntervalEntry);
        }
        sum += schedule.gcl[i].intervalNs;
    }
    return (sum == schedule.cycleTimeNs) ? Status::Ok()
                                         : Status::Err(ErrorCode::kIntervalSumMismatch);
}

Status GateControlManager::Validate(const PortConfig& config, DelayBounds& bounds) noexcept
{
    bounds.fill(kNoBound);
    if (config.port >= kMaxSwitchPorts)
    {
        return Status::Err(ErrorCode::kInvalidArgument);
    }
    TSN_RETURN_IF_ERR(CheckTraffic(config));
    TSN_RETURN_IF_ERR(CheckStructure(config.schedule));

    u64 longest = 0ULL;
    for (std::size_t i = 0U; i < config.schedule.entryCount; ++i)
    {
        if (config.schedule.gcl[i].gates == kSafetyOnly)
        {
            longest = Larger(longest, config.schedule.gcl[i].intervalNs);
        }
    }
    if (longest == 0ULL)
    {
        return Status::Err(ErrorCode::kSafetyWindowAbsent);
    }
    if (longest < FrameTimeNs(config.traffic[kSafetyClass], config.linkMbps))
    {
        return Status::Err(ErrorCode::kSafetyWindowTooShort);
    }

    analysis_.Compute(config, bounds);
    for (std::size_t i = 0U; i < kTrafficClasses; ++i)
    {
        const u64 deadline = config.traffic[i].deadlineNs;
        if ((deadline != 0ULL) && (bounds[i] > deadline))
        {
            return Status::Err(ErrorCode::kDeadlineViolation);
        }
    }
    return Status::Ok();
}

// ─── Change and read-back ────────────────────────────────────────────────────

void GateControlManager::Reset() noexcept
{
    for (Port& port : ports_)
    {
        port.phase = Phase::kUnused;
    }
}

Status GateControlManager::Prepare(const PortConfig& config) noexcept
{
    DelayBounds bounds {};
    TSN_RETURN_IF_ERR(Validate(config, bounds));
    Port& port    = ports_[config.port];
    port.phase    = Phase::kPrepared;
    port.schedule = config.schedule;
    port.bounds   = bounds;
    return Status::Ok();
}

Status GateControlManager::FindStart(const ScheduleParams& schedule, u64& leadNs,
                                     PtpTimestamp& start) const noexcept
{
    PtpTimestamp time {};
    TSN_RETURN_IF_ERR(hal_.ReadClock(time));
    if (!IsValid(time))
    {
        return Status::Err(ErrorCode::kHalFailed);
    }
    const PtpTimestamp earliest = Add(time, leadNs);
    u64                span     = 0ULL;
    if (SpanNs(schedule.baseTime, earliest, span))
    {
        const u64 cycles = DivideUp(span, schedule.cycleTimeNs);
        start            = Add(schedule.baseTime, cycles * schedule.cycleTimeNs);
        return Status::Ok();
    }
    // The base time lies ahead. A start that is far away is an error in the configuration or
    // in the clock.
    if ((!SpanNs(earliest, schedule.baseTime, span)) || (span > kNsPerSecond))
    {
        return Status::Err(ErrorCode::kInvalidArgument);
    }
    start = schedule.baseTime;
    leadNs += span;
    return Status::Ok();
}

Status GateControlManager::Activate(u8 port, u64 leadNs, u64 nowNs) noexcept
{
    if (!IsPrepared(port))
    {
        return Status::Err(ErrorCode::kNotInitialised);
    }
    PtpTimestamp start {};
    TSN_RETURN_IF_ERR(FindStart(ports_[port].schedule, leadNs, start));
    ports_[port].schedule.baseTime = start;
    return Request(port, leadNs, nowNs);
}

Status GateControlManager::Update(const PortConfig& config, u64 leadNs, u64 nowNs) noexcept
{
    if (!IsActive(config.port))
    {
        return Status::Err(ErrorCode::kNotPermitted);
    }
    DelayBounds  bounds {};
    PtpTimestamp start {};
    TSN_RETURN_IF_ERR(Validate(config, bounds));
    TSN_RETURN_IF_ERR(FindStart(config.schedule, leadNs, start));
    Port& port             = ports_[config.port];
    port.schedule          = config.schedule;
    port.schedule.baseTime = start;
    port.bounds            = bounds;
    return Request(config.port, leadNs, nowNs);
}

Status GateControlManager::ActivateSafeSchedule(u8 port, u64 leadNs, u64 nowNs) noexcept
{
    if (port >= kMaxSwitchPorts)
    {
        return Status::Err(ErrorCode::kInvalidArgument);
    }
    ScheduleParams& schedule = ports_[port].schedule;
    schedule.cycleTimeNs     = kSafeCycleNs;
    schedule.entryCount      = 1U;
    schedule.gcl[0U]         = GclEntry { kSafetyOnly, static_cast<u32>(kSafeCycleNs) };
    schedule.baseTime        = PtpTimestamp { 0ULL, 0U };

    // One phase is as good as another. Without a readable clock the switch starts at once.
    PtpTimestamp time {};
    if (hal_.ReadClock(time).IsOk() && IsValid(time))
    {
        schedule.baseTime = Add(time, leadNs);
    }
    ports_[port].bounds.fill(kNoBound);
    return Request(port, leadNs, nowNs);
}

Status GateControlManager::Request(u8 port, u64 leadNs, u64 nowNs) noexcept
{
    Port& entry         = ports_[port];
    entry.phase         = Phase::kPending;
    entry.requestedAtNs = nowNs;
    // The start is at most one cycle after the lead. Another cycle is for the switch.
    entry.limitNs = leadNs + (2ULL * entry.schedule.cycleTimeNs);
    return hal_.ApplySchedule(port, entry.schedule);
}

Status GateControlManager::Poll(u8 port, u64 nowNs) noexcept
{
    if (!IsPending(port))
    {
        return Status::Err(ErrorCode::kNotPermitted);
    }
    Port& entry   = ports_[port];
    bool  pending = true;
    TSN_RETURN_IF_ERR(hal_.IsSwapPending(port, pending));
    if (pending)
    {
        return Status::Err((ElapsedNs(nowNs, entry.requestedAtNs) > entry.limitNs)
                               ? ErrorCode::kHalTimeout
                               : ErrorCode::kSwapPending);
    }
    entry.phase           = Phase::kActive;
    const Status verified = Verify(port);
    if (verified.IsError())
    {
        entry.phase = Phase::kPending;
    }
    return verified;
}

Status GateControlManager::Verify(u8 port) noexcept
{
    if (!IsActive(port))
    {
        return Status::Err(ErrorCode::kNotPermitted);
    }
    const ScheduleParams& expected = ports_[port].schedule;
    readBack_.entryCount           = 0U;
    TSN_RETURN_IF_ERR(hal_.ReadSchedule(port, readBack_));

    bool same = (readBack_.entryCount == expected.entryCount)
                && (readBack_.cycleTimeNs == expected.cycleTimeNs) && IsValid(readBack_.baseTime)
                && SamePhase(expected.baseTime, readBack_.baseTime, expected.cycleTimeNs);
    for (std::size_t i = 0U; same && (i < expected.entryCount); ++i)
    {
        same = (readBack_.gcl[i].gates == expected.gcl[i].gates)
               && (readBack_.gcl[i].intervalNs == expected.gcl[i].intervalNs);
    }
    return same ? Status::Ok() : Status::Err(ErrorCode::kScheduleMismatch);
}

bool GateControlManager::IsPrepared(u8 port) const noexcept
{
    return (port < kMaxSwitchPorts) && (ports_[port].phase != Phase::kUnused);
}

bool GateControlManager::IsActive(u8 port) const noexcept
{
    return (port < kMaxSwitchPorts) && (ports_[port].phase == Phase::kActive);
}

bool GateControlManager::IsPending(u8 port) const noexcept
{
    return (port < kMaxSwitchPorts) && (ports_[port].phase == Phase::kPending);
}

Status GateControlManager::GetBounds(u8 port, DelayBounds& bounds) const noexcept
{
    if (!IsPrepared(port))
    {
        return Status::Err(ErrorCode::kNotInitialised);
    }
    bounds = ports_[port].bounds;
    return Status::Ok();
}

} // namespace tsn
} // namespace norxs
