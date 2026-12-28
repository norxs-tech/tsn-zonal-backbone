// SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
// SPDX-FileCopyrightText: (c) 2026 norxs Technology LLC <contact@norxs.com>
/**
 * =====================================================================================
 * @file        GateControlManager.hpp
 * @brief       Gate schedules: checks before the switch is touched, upper bounds for the
 *              delay of every class, change at the start of a cycle, read-back.
 * @project     Deterministic TSN Zonal Backbone
 * @standards   AUTOSAR C++14, IEEE 802.1Q (scheduled traffic)
 * @author      norxs-lab
 * @copyright   (c) 2026 norxs Technology LLC. All rights reserved.
 * =====================================================================================
 */

#ifndef NORXS_TSN_GATE_CONTROL_MANAGER_HPP
#define NORXS_TSN_GATE_CONTROL_MANAGER_HPP

#include "SwitchHal.hpp"
#include "TsnTypes.hpp"

namespace norxs {
namespace tsn {

/// The delay of a class has no upper bound.
static constexpr u64 kNoBound = ~0ULL;

/// Upper bound of the delay at the port, from the arrival of a frame to its last bit on
/// the link, for each class.
using DelayBounds = std::array<u64, kTrafficClasses>;

/**
 * @brief Delay bounds of a port with time-aware gates and strict priority.
 *
 *        The model follows the transmission rules of IEEE 802.1Q: a frame starts only if
 *        it ends before the gate of its class closes, frames are not preempted, and the
 *        open class with the highest priority goes first. For each class it includes the
 *        waiting time for the gate, one frame of a lower class that is already on the
 *        link, the part of a window that is too short for the next frame, and the traffic
 *        of all higher classes that share a window. See docs/architecture.md.
 */
class DelayAnalysis final
{
public:
    /// The schedule must have passed GateControlManager::CheckStructure().
    void Compute(const PortConfig& config, DelayBounds& bounds) noexcept;

private:
    struct Window
    {
        u64      startNs;
        u64      lengthNs;
        u64      blockingNs; ///< Longest frame of a lower class that can occupy the start
        GateMask gates;
    };

    struct Demand
    {
        u64 fixedNs; ///< Link time independent of the length of the interval
        u64 ratePpm; ///< Share of the link time that grows with the interval
    };

    void CollectWindows(const PortConfig& config, u8 trafficClass) noexcept;
    u64  BoundOfClass(const PortConfig& config, u8 trafficClass,
                      const DelayBounds& bounds) const noexcept;
    bool HigherTraffic(const PortConfig& config, u8 trafficClass, const DelayBounds& bounds,
                       Demand& demand) const noexcept;
    u64  BoundWithinWindow(const Demand& own, const Demand& higher, u64 frameNs) const noexcept;
    u64  BoundFromRate(const Demand& own, const Demand& higher, u64 frameNs) const noexcept;
    u64  GapAfter(std::size_t index) const noexcept;

    std::array<Window, kMaxGclEntries / 2U> windows_ {};
    std::size_t count_ { 0U };
    u64         cycleNs_ { 0U };
};

class GateControlManager final
{
public:
    explicit GateControlManager(SwitchHal& hal) noexcept : hal_(hal) {}

    GateControlManager(const GateControlManager&)            = delete;
    GateControlManager& operator=(const GateControlManager&) = delete;

    /// Number of entries, lengths, sum and base time.
    TSN_NODISCARD static Status CheckStructure(const ScheduleParams& schedule) noexcept;

    /**
     * @brief All checks of a schedule. The switch is not touched.
     * @param bounds The delay bounds, valid if the structure is correct.
     */
    TSN_NODISCARD Status Validate(const PortConfig& config, DelayBounds& bounds) noexcept;

    /// Forget all ports.
    void Reset() noexcept;

    /// Check a schedule and keep it for Activate().
    TSN_NODISCARD Status Prepare(const PortConfig& config) noexcept;

    /**
     * @brief Hand the schedule of a port to the switch, with a start in the future.
     * @param leadNs Time that the switch needs before the start.
     */
    TSN_NODISCARD Status Activate(u8 port, u64 leadNs, u64 nowNs) noexcept;

    /**
     * @brief Check a new schedule and hand it to the switch while the old one is running.
     *        If a check fails, the old one stays in force. The bounds are those of the new
     *        schedule alone. Frames that wait at the change add to them, see section 4 of
     *        docs/architecture.md.
     */
    TSN_NODISCARD Status Update(const PortConfig& config, u64 leadNs, u64 nowNs) noexcept;

    /// Close all gates but the one of the safety class, which stays open for the whole
    /// cycle. This schedule does not depend on the network time.
    TSN_NODISCARD Status ActivateSafeSchedule(u8 port, u64 leadNs, u64 nowNs) noexcept;

    /**
     * @brief Follow a pending change of the port.
     * @return kSwapPending while it waits, kHalTimeout if it did not happen in time,
     *         otherwise the outcome of Verify().
     */
    TSN_NODISCARD Status Poll(u8 port, u64 nowNs) noexcept;

    /// Compare the schedule that the switch is running with the one that was applied.
    TSN_NODISCARD Status Verify(u8 port) noexcept;

    bool IsPrepared(u8 port) const noexcept;
    /// The switch has confirmed the schedule.
    bool IsActive(u8 port) const noexcept;
    bool IsPending(u8 port) const noexcept;

    /// Delay bounds of the prepared schedule.
    TSN_NODISCARD Status GetBounds(u8 port, DelayBounds& bounds) const noexcept;

private:
    enum class Phase : u8
    {
        kUnused,
        kPrepared,
        kPending,
        kActive
    };

    struct Port
    {
        Phase          phase;
        u64            requestedAtNs;
        u64            limitNs; ///< Time after the request within which the change must happen
        DelayBounds    bounds;
        ScheduleParams schedule;
    };

    /// Find the first start of a cycle after the lead.
    TSN_NODISCARD Status FindStart(const ScheduleParams& schedule, u64& leadNs,
                                                 PtpTimestamp& start) const noexcept;
    TSN_NODISCARD Status Request(u8 port, u64 leadNs, u64 nowNs) noexcept;

    SwitchHal&                        hal_;
    DelayAnalysis                     analysis_ {};
    std::array<Port, kMaxSwitchPorts> ports_ {};
    ScheduleParams                    readBack_ {};
};

} // namespace tsn
} // namespace norxs

#endif // NORXS_TSN_GATE_CONTROL_MANAGER_HPP
