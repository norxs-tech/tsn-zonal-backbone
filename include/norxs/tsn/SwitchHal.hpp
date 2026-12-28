// SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
// SPDX-FileCopyrightText: (c) 2026 norxs Technology LLC <contact@norxs.com>
/**
 * =====================================================================================
 * @file        SwitchHal.hpp
 * @brief       Interface to the switch and its clock. The integration implements it for its
 *              device; this repository contains no register addresses.
 * @project     Deterministic TSN Zonal Backbone
 * @standards   AUTOSAR C++14, IEEE 802.1Q, IEEE 802.1AS, IEEE 802.1CB, IEEE 802.1AE
 * @author      norxs-lab
 * @copyright   (c) 2026 norxs Technology LLC. All rights reserved.
 * =====================================================================================
 */

#ifndef NORXS_TSN_SWITCH_HAL_HPP
#define NORXS_TSN_SWITCH_HAL_HPP

#include "TsnTypes.hpp"

namespace norxs {
namespace tsn {

using MacsecKey = std::array<u8, 16U>;

struct MacsecChannelConfig
{
    u8                 channel; ///< 0 to kMaxMacsecChannels - 1
    std::array<u8, 8U> sci;     ///< Secure Channel Identifier
    MacsecKey          key;
    u32                replayWindow;
    bool               encrypt; ///< false: authentication only
    bool               receive;
};

/**
 * The functions do not throw, do not allocate and return within a bounded time. An error is
 * kHalFailed or kHalTimeout. A value that could not be read is an error as well, never a
 * default.
 */
class SwitchHal
{
public:
    SwitchHal()                            = default;
    virtual ~SwitchHal()                   = default;
    SwitchHal(const SwitchHal&)            = delete;
    SwitchHal& operator=(const SwitchHal&) = delete;

    /// Reset and basic configuration of the switch. Filters, streams, MACsec channels and
    /// schedules of an earlier operation are gone afterwards. Frame preemption and the
    /// credit-based shaper are off, because the delay bounds assume it.
    TSN_NODISCARD virtual Status Init() noexcept = 0;
    virtual u8 PortCount() const noexcept = 0;

    // ─── Clock ───────────────────────────────────────────────────────────────

    /// Seconds and nanoseconds belong to the same instant.
    TSN_NODISCARD virtual Status ReadClock(PtpTimestamp& time) const noexcept = 0;

    /// Change of the rate relative to the free oscillator, in parts per billion.
    TSN_NODISCARD virtual Status SetClockRate(i32 ppb) noexcept = 0;

    /// Add a value to the time in one step.
    TSN_NODISCARD virtual Status StepClock(i64 deltaNs) noexcept = 0;

    // ─── Schedule (IEEE 802.1Qbv) ────────────────────────────────────────────

    /**
     * @brief Write the schedule into the administrative list and request the change. The
     *        switch changes at the next start of a cycle that baseTime defines, without
     *        an interruption of the running schedule before.
     */
    TSN_NODISCARD virtual Status ApplySchedule(u8 port, const ScheduleParams& schedule) noexcept = 0;

    /// Is the change that ApplySchedule() has requested still pending?
    TSN_NODISCARD virtual Status IsSwapPending(u8 port, bool& pending) const noexcept = 0;

    /// Read the list that the switch is running.
    TSN_NODISCARD virtual Status ReadSchedule(u8 port, ScheduleParams& schedule) const noexcept = 0;

    // ─── Ingress policing (IEEE 802.1Qci) ────────────────────────────────────

    TSN_NODISCARD virtual Status SetStreamFilter(const StreamFilter& filter) noexcept = 0;
    TSN_NODISCARD virtual Status GetStreamDrops(u16 handle, u64& drops) const noexcept = 0;

    // ─── Redundant streams (IEEE 802.1CB) ────────────────────────────────────

    TSN_NODISCARD virtual Status RegisterFrerStream(const FrerStreamEntry& entry) noexcept = 0;
    TSN_NODISCARD virtual Status DeregisterFrerStream(u16 handle) noexcept = 0;
    /// Counters since the registration, for streams with recovery in the switch.
    TSN_NODISCARD virtual Status GetFrerCounters(u16           handle,
                                                 FrerCounters& counters) const noexcept = 0;

    // ─── MACsec (IEEE 802.1AE) ───────────────────────────────────────────────

    /// Load the key into the switch. The function keeps no copy of it.
    TSN_NODISCARD virtual Status ConfigureMacsec(const MacsecChannelConfig& config) noexcept = 0;
    /// Change to a new key without losing frames.
    TSN_NODISCARD virtual Status RotateMacsecKey(u8 channel, const MacsecKey& key) noexcept = 0;
    /// Frames since the configuration that failed the authentication or the replay check.
    TSN_NODISCARD virtual Status GetMacsecAuthFailures(u8 channel, u64& failures) const noexcept = 0;
};

} // namespace tsn
} // namespace norxs

#endif // NORXS_TSN_SWITCH_HAL_HPP
