// SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
// SPDX-FileCopyrightText: (c) 2026 norxs Technology LLC <contact@norxs.com>
/**
 * =====================================================================================
 * @file        PtpClockManager.hpp
 * @brief       Clock of the node: follows a grandmaster that the configuration names,
 *              rejects implausible measurements, bridges a loss of the time source for a
 *              limited time.
 * @project     Deterministic TSN Zonal Backbone
 * @standards   AUTOSAR C++14, IEEE 802.1AS
 * @author      norxs-lab
 * @copyright   (c) 2026 norxs Technology LLC. All rights reserved.
 * =====================================================================================
 */

#ifndef NORXS_TSN_PTP_CLOCK_MANAGER_HPP
#define NORXS_TSN_PTP_CLOCK_MANAGER_HPP

#include "SwitchHal.hpp"
#include "TsnTypes.hpp"

namespace norxs {
namespace tsn {

using ClockIdentity = std::array<u8, 8U>;

enum class PtpState : u8
{
    kFreeRun = 0U, ///< No usable time
    kLocking,      ///< Measurements arrive, the clock is not yet usable
    kLocked,       ///< The last measurements were within the lock threshold
    kHoldover,     ///< No such measurement for some time. The uncertainty grows
    kGrandmaster   ///< This node is the time source
};

/// The grandmaster is fixed, as usual in a vehicle network. There is no election.
struct PtpConfig
{
    bool          isGrandmaster;
    ClockIdentity grandmaster;      ///< The only accepted source
    u32           syncIntervalNs;   ///< Interval of the Sync messages, 1 ms to 1 s
    u32           syncTimeoutNs;    ///< More than one and at most four intervals
    u32           lockThresholdNs;  ///< Largest deviation of a locked clock
    u8            lockCount;        ///< Measurements in a row that lead to the lock, 2 or more
    u32           stepThresholdNs;  ///< Before the lock, larger deviations are corrected at once
    u32           maxRatePpb;       ///< Limit of the correction, up to 1,000,000
    u32           maxPathDelayNs;   ///< Largest plausible delay of the link
    u32           holdoverDriftPpb; ///< Largest rate error without measurements: 11/8 *
                                    ///< threshold / interval, and the change of the oscillator
    u32           holdoverBudgetNs; ///< Largest tolerated uncertainty
};

/// A Sync message with the values of its Follow_Up.
struct SyncMeasurement
{
    ClockIdentity grandmaster;
    u16           sequenceId;
    PtpTimestamp  origin;       ///< Time of the grandmaster
    i64           correctionNs; ///< Sum of the correction fields
    PtpTimestamp  received;     ///< Local clock at the arrival
};

/// The four times of a peer delay measurement.
struct PdelayMeasurement
{
    PtpTimestamp requestSent;      ///< Local clock
    PtpTimestamp requestReceived;  ///< Clock of the neighbour
    PtpTimestamp responseSent;     ///< Clock of the neighbour
    PtpTimestamp responseReceived; ///< Local clock
};

class PtpClockManager final
{
public:
    explicit PtpClockManager(SwitchHal& hal) noexcept : hal_(hal) {}

    PtpClockManager(const PtpClockManager&)            = delete;
    PtpClockManager& operator=(const PtpClockManager&) = delete;

    TSN_NODISCARD static Status Check(const PtpConfig& config) noexcept;
    TSN_NODISCARD Status        Init(const PtpConfig& config) noexcept;

    /// @return kSampleRejected if the measurement was not used, or the error of the clock.
    TSN_NODISCARD Status OnSync(const SyncMeasurement& sync, u64 nowNs) noexcept;
    TSN_NODISCARD Status OnPdelay(const PdelayMeasurement& pdelay) noexcept;

    /// @return kHoldoverExpired in the call that ends the validity of the time.
    TSN_NODISCARD Status Tick(u64 nowNs) noexcept;

    PtpState State() const noexcept { return state_; }

    /// May the schedules rely on the clock?
    bool TimeValid() const noexcept;

    /**
     * @brief Upper bound of the deviation from the grandmaster while TimeValid() holds: the
     *        lock threshold plus the drift since the last measurement within it.
     */
    u64 UncertaintyNs(u64 nowNs) const noexcept;

    u32 PathDelayNs() const noexcept { return pathDelayNs_; }
    i64 LastOffsetNs() const noexcept { return lastOffsetNs_; }
    i32 RatePpb() const noexcept { return ratePpb_; }
    u32 RejectedSamples() const noexcept { return rejected_; }

private:
    TSN_NODISCARD bool   OffsetOf(const SyncMeasurement& sync, i64& offsetNs) const noexcept;
    TSN_NODISCARD Status Reject() noexcept;
    TSN_NODISCARD Status Step(i64 offsetNs) noexcept;
    TSN_NODISCARD Status Steer(i64 offsetNs) noexcept;

    SwitchHal& hal_;
    PtpConfig  config_ {};
    PtpState   state_ { PtpState::kFreeRun };
    u64        lastSyncNs_ { 0U }; ///< Last measurement that was used
    u64        lastGoodNs_ { 0U }; ///< Last one within the lock threshold
    i64        lastOffsetNs_ { 0 };
    i64        integralPpb_ { 0 };
    i32        ratePpb_ { 0 };
    u32        pathDelayNs_ { 0U };
    u32        rejected_ { 0U };
    u16        lastSequenceId_ { 0U };
    u8         good_ { 0U };
    bool       correcting_ { false }; ///< The rate contains a correction for one interval
    bool       pathDelayKnown_ { false };
    bool       sequenceKnown_ { false };
    bool       initialised_ { false };
};

} // namespace tsn
} // namespace norxs

#endif // NORXS_TSN_PTP_CLOCK_MANAGER_HPP
