// SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
// SPDX-FileCopyrightText: (c) 2026 norxs Technology LLC <contact@norxs.com>
/**
 * =====================================================================================
 * @file        PtpClockManager.cpp
 * @brief       Implementation of the clock servo, the plausibility checks and the holdover.
 * @project     Deterministic TSN Zonal Backbone
 * @standards   AUTOSAR C++14, IEEE 802.1AS
 * @author      norxs-lab
 * @copyright   (c) 2026 norxs Technology LLC. All rights reserved.
 * =====================================================================================
 */

#include "norxs/tsn/PtpClockManager.hpp"

namespace norxs {
namespace tsn {

namespace {

constexpr i64 kNsPerSecondSigned = 1000000000;
constexpr i64 kPpb               = 1000000000;

constexpr u32 kMinSyncIntervalNs  = 1000000U;
constexpr u32 kMaxSyncIntervalNs  = 1000000000U;
constexpr u32 kMaxStepThresholdNs = 100000000U;
constexpr u32 kMaxRateLimitPpb    = 1000000U;
constexpr i64 kMaxCorrectionNs    = kNsPerSecondSigned;

/// Differences between two clocks are limited to this many seconds.
constexpr i64 kMaxDifferenceSeconds = 4000000000;

/// A correction is meant for one interval. If the next measurements are missing, it stays
/// active until the timeout, and the drift limit below covers up to four intervals.
constexpr u32 kMaxTimeoutIntervals = 4U;

/// Each measurement corrects half of the deviation. An eighth goes into the integral part,
/// which takes over the rate error of the oscillator. The loop is stable, with a damping
/// that lets a deviation decay without lasting oscillation.
constexpr i64 kProportionalDivisor = 2;
constexpr i64 kIntegralDivisor     = 8;

/// Two measurements in a row within the lock threshold L prove that the learned rate is
/// wrong by at most 11/8 * L per interval (derivation: docs/architecture.md).
constexpr u64 kRateErrorFactor  = 11ULL;
constexpr u64 kRateErrorDivisor = 8ULL;
constexpr u8  kMinLockCount     = 2U;

/// Two oscillators within the 100 ppm of IEEE 802.1AS differ by at most 200 ppm.
constexpr i64 kMaxNeighbourRatePpm = 200;

/// Longest duration of a peer delay measurement.
constexpr i64 kMaxTurnaroundNs = 100000000;

/// Weight of a new path delay: 1/8.
constexpr i64 kPathDelayWeight = 8;

constexpr i64 Magnitude(i64 value) noexcept { return (value < 0) ? -value : value; }

constexpr i64 Clamp(i64 value, i64 limit) noexcept
{
    return (value > limit) ? limit : ((value < -limit) ? -limit : value);
}

/// a - b in ns. False if a time is malformed or the difference is out of range.
bool Difference(const PtpTimestamp& a, const PtpTimestamp& b, i64& result) noexcept
{
    if ((!IsValid(a)) || (!IsValid(b)))
    {
        return false;
    }
    const i64 seconds = static_cast<i64>(a.seconds) - static_cast<i64>(b.seconds);
    if (Magnitude(seconds) > kMaxDifferenceSeconds)
    {
        return false;
    }
    result = ((seconds * kNsPerSecondSigned) + static_cast<i64>(a.nanoseconds))
             - static_cast<i64>(b.nanoseconds);
    return true;
}

} // namespace

// ─── Configuration ───────────────────────────────────────────────────────────

Status PtpClockManager::Check(const PtpConfig& config) noexcept
{
    if (config.isGrandmaster)
    {
        return Status::Ok();
    }
    const bool intervalValid = (config.syncIntervalNs >= kMinSyncIntervalNs)
                               && (config.syncIntervalNs <= kMaxSyncIntervalNs);
    const bool timeoutValid  = (config.syncTimeoutNs > config.syncIntervalNs)
                              && ((config.syncTimeoutNs / kMaxTimeoutIntervals)
                                  <= config.syncIntervalNs);
    const bool lockValid = (config.lockThresholdNs != 0U) && (config.lockCount >= kMinLockCount)
                           && (config.stepThresholdNs > config.lockThresholdNs)
                           && (config.stepThresholdNs <= kMaxStepThresholdNs);
    const bool limitsValid = (config.maxRatePpb != 0U) && (config.maxRatePpb <= kMaxRateLimitPpb)
                             && (config.maxPathDelayNs != 0U);
    // The uncertainty starts with the lock threshold. It must not exceed the largest
    // deviation that the clock can correct without a step.
    const bool budgetValid = (config.holdoverBudgetNs > config.lockThresholdNs)
                             && (config.holdoverBudgetNs <= config.stepThresholdNs);
    const u64 rateError = (static_cast<u64>(config.lockThresholdNs) * kRateErrorFactor
                           * static_cast<u64>(kPpb))
                          / kRateErrorDivisor;
    const bool driftValid =
        (config.holdoverDriftPpb <= kMaxRateLimitPpb)
        && ((static_cast<u64>(config.holdoverDriftPpb) * config.syncIntervalNs) >= rateError);
    const bool valid = intervalValid && timeoutValid && lockValid && limitsValid && budgetValid
                       && driftValid;
    return valid ? Status::Ok() : Status::Err(ErrorCode::kInvalidArgument);
}

Status PtpClockManager::Init(const PtpConfig& config) noexcept
{
    initialised_ = false;
    TSN_RETURN_IF_ERR(Check(config));
    config_          = config;
    state_           = config.isGrandmaster ? PtpState::kGrandmaster : PtpState::kFreeRun;
    lastSyncNs_      = 0ULL;
    lastGoodNs_      = 0ULL;
    lastOffsetNs_    = 0;
    integralPpb_     = 0;
    ratePpb_         = 0;
    pathDelayNs_     = 0U;
    rejected_        = 0U;
    lastSequenceId_  = 0U;
    good_            = 0U;
    correcting_      = false;
    pathDelayKnown_  = false;
    sequenceKnown_   = false;
    TSN_RETURN_IF_ERR(hal_.SetClockRate(0));
    initialised_ = true;
    return Status::Ok();
}

// ─── Measurements ────────────────────────────────────────────────────────────

Status PtpClockManager::Reject() noexcept
{
    rejected_ += (rejected_ != ~0U) ? 1U : 0U;
    return Status::Err(ErrorCode::kSampleRejected);
}

Status PtpClockManager::OnPdelay(const PdelayMeasurement& pdelay) noexcept
{
    if (!initialised_)
    {
        return Status::Err(ErrorCode::kNotInitialised);
    }
    i64 roundTrip  = 0;
    i64 turnaround = 0;
    if ((!Difference(pdelay.responseReceived, pdelay.requestSent, roundTrip))
        || (!Difference(pdelay.responseSent, pdelay.requestReceived, turnaround))
        || (turnaround < 0) || (roundTrip < 0) || (roundTrip > kMaxTurnaroundNs))
    {
        return Reject();
    }
    // The clocks run at slightly different rates. During the turnaround this can make the
    // delay appear negative by the tolerance.
    const i64 tolerance = ((turnaround * kMaxNeighbourRatePpm) / 1000000) + 1;
    const i64 delay     = (roundTrip - turnaround) / 2;
    if ((delay < -tolerance) || (delay > static_cast<i64>(config_.maxPathDelayNs)))
    {
        return Reject();
    }
    const i64 measured = (delay > 0) ? delay : 0;
    const i64 previous = static_cast<i64>(pathDelayNs_);
    pathDelayNs_       = static_cast<u32>(
        pathDelayKnown_ ? (previous + ((measured - previous) / kPathDelayWeight)) : measured);
    pathDelayKnown_ = true;
    return Status::Ok();
}

bool PtpClockManager::OffsetOf(const SyncMeasurement& sync, i64& offsetNs) const noexcept
{
    i64 difference = 0;
    if ((sync.correctionNs < -kMaxCorrectionNs) || (sync.correctionNs > kMaxCorrectionNs)
        || (!Difference(sync.received, sync.origin, difference)))
    {
        return false;
    }
    offsetNs = (difference - sync.correctionNs) - static_cast<i64>(pathDelayNs_);
    return true;
}

Status PtpClockManager::OnSync(const SyncMeasurement& sync, u64 nowNs) noexcept
{
    if ((!initialised_) || (state_ == PtpState::kGrandmaster))
    {
        return Status::Err(ErrorCode::kNotPermitted);
    }
    // Before the first measurement of the path delay, the offset is unknown.
    i64        offset   = 0;
    const bool repeated = sequenceKnown_ && (sync.sequenceId == lastSequenceId_);
    if ((sync.grandmaster != config_.grandmaster) || repeated || (!pathDelayKnown_)
        || (!OffsetOf(sync, offset)))
    {
        return Reject();
    }
    lastSequenceId_ = sync.sequenceId;
    sequenceKnown_  = true;
    lastOffsetNs_   = offset;

    const u64  deviation = static_cast<u64>(Magnitude(offset));
    const bool good      = deviation <= config_.lockThresholdNs;
    if (TimeValid())
    {
        // The schedules rely on the clock. A value outside its uncertainty cannot be right,
        // unless the source is wrong. In both cases it must not move the clock.
        const u64 uncertainty = UncertaintyNs(nowNs);
        if ((deviation > uncertainty) || (deviation > config_.holdoverBudgetNs))
        {
            return Reject();
        }
    }
    else if (state_ == PtpState::kFreeRun)
    {
        state_ = PtpState::kLocking;
        good_  = 0U;
    }
    else
    {
        // kLocking: the count continues.
    }
    // A usable clock needs two good measurements in a row to renew the bound of its rate.
    const u8 needed  = TimeValid() ? kMinLockCount : config_.lockCount;
    const u8 counted = (good_ < config_.lockCount) ? static_cast<u8>(good_ + 1U) : good_;
    good_            = good ? counted : static_cast<u8>(0U);
    if (good_ >= needed)
    {
        state_      = PtpState::kLocked;
        lastGoodNs_ = nowNs;
    }
    lastSyncNs_ = nowNs;
    return (deviation > config_.stepThresholdNs) ? Step(offset) : Steer(offset);
}

// ─── Clock ───────────────────────────────────────────────────────────────────

Status PtpClockManager::Step(i64 offsetNs) noexcept
{
    integralPpb_ = 0;
    ratePpb_     = 0;
    correcting_  = false;
    TSN_RETURN_IF_ERR(hal_.SetClockRate(0));
    return hal_.StepClock(-offsetNs);
}

Status PtpClockManager::Steer(i64 offsetNs) noexcept
{
    // The offset is at most 100 ms here, so that the product stays below 2^63.
    const i64 limit   = static_cast<i64>(config_.maxRatePpb);
    const i64 fullPpb = (offsetNs * kPpb) / static_cast<i64>(config_.syncIntervalNs);
    integralPpb_      = Clamp(integralPpb_ + (fullPpb / kIntegralDivisor), limit);
    ratePpb_    = static_cast<i32>(-Clamp(integralPpb_ + (fullPpb / kProportionalDivisor), limit));
    correcting_ = true;
    return hal_.SetClockRate(ratePpb_);
}

Status PtpClockManager::Tick(u64 nowNs) noexcept
{
    if (!initialised_)
    {
        return Status::Err(ErrorCode::kNotInitialised);
    }
    if (state_ == PtpState::kGrandmaster)
    {
        return Status::Ok();
    }
    const bool silent = ElapsedNs(nowNs, lastSyncNs_) > config_.syncTimeoutNs;
    if (silent && correcting_)
    {
        // Without measurements, only the learned rate of the oscillator continues.
        correcting_ = false;
        ratePpb_    = static_cast<i32>(-integralPpb_);
        TSN_RETURN_IF_ERR(hal_.SetClockRate(ratePpb_));
    }
    if (silent && (state_ == PtpState::kLocking))
    {
        state_ = PtpState::kFreeRun;
    }
    if (TimeValid())
    {
        if (UncertaintyNs(nowNs) > config_.holdoverBudgetNs)
        {
            state_ = PtpState::kFreeRun;
            return Status::Err(ErrorCode::kHoldoverExpired);
        }
        if (ElapsedNs(nowNs, lastGoodNs_) > config_.syncTimeoutNs)
        {
            state_ = PtpState::kHoldover;
        }
    }
    return Status::Ok();
}

bool PtpClockManager::TimeValid() const noexcept
{
    return initialised_
           && ((state_ == PtpState::kLocked) || (state_ == PtpState::kHoldover)
               || (state_ == PtpState::kGrandmaster));
}

u64 PtpClockManager::UncertaintyNs(u64 nowNs) const noexcept
{
    if (state_ == PtpState::kGrandmaster)
    {
        return 0ULL;
    }
    // The limit of a day keeps the product below 2^64. Every budget is spent by then.
    constexpr u64 kDayNs  = 86400ULL * kNsPerSecond;
    const u64     elapsed = ElapsedNs(nowNs, lastGoodNs_);
    const u64     limited = (elapsed < kDayNs) ? elapsed : kDayNs;
    return config_.lockThresholdNs
           + (((limited / 1000ULL) * config_.holdoverDriftPpb) / 1000000ULL);
}

} // namespace tsn
} // namespace norxs
