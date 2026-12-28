// SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
// SPDX-FileCopyrightText: (c) 2026 norxs Technology LLC <contact@norxs.com>
/**
 * =====================================================================================
 * @file        TsnOrchestrator.hpp
 * @brief       Start-up, supervision and safe state of the backbone at one switch.
 * @project     Deterministic TSN Zonal Backbone
 * @standards   AUTOSAR C++14, IEEE 802.1Q, IEEE 802.1AS, IEEE 802.1CB, IEEE 802.1AE
 * @author      norxs-lab
 * @copyright   (c) 2026 norxs Technology LLC. All rights reserved.
 * =====================================================================================
 */

#ifndef NORXS_TSN_ORCHESTRATOR_HPP
#define NORXS_TSN_ORCHESTRATOR_HPP

#include "FrerManager.hpp"
#include "GateControlManager.hpp"
#include "PtpClockManager.hpp"
#include "SwitchHal.hpp"
#include "TsnTypes.hpp"

namespace norxs {
namespace tsn {

struct OrchestratorConfig
{
    PtpConfig ptp;

    u8                                             portCount;
    std::array<PortConfig, kMaxSwitchPorts>        ports;
    u8                                             streamCount;
    std::array<FrerStreamEntry, kMaxFrerStreams>   streams;
    u8                                             filterCount;
    std::array<StreamFilter, kMaxStreamFilters>    filters;

    u64 startTimeoutNs;    ///< Limit for the time from Start() to kRunning
    u64 activationLeadNs;  ///< Time that the switch needs before a schedule starts
    u64 checkPeriodNs;     ///< Interval of the checks of the switch
    u64 maxTickGapNs;      ///< Longest accepted time between two calls of Tick()
    u64 recoveryTimeNs;    ///< Time without a finding before kDegraded ends
    u8  confirmCount;      ///< Failed checks in a row before the safe state
    u32 maxAuthFailures;   ///< Tolerated MACsec failures of a channel per check period
    u32 maxFilterDrops;    ///< Tolerated drops of a filter per check period
};

enum class OrchestratorState : u8
{
    kUninitialised = 0U,
    kReady,         ///< Configuration accepted, Start() is awaited
    kSynchronising, ///< Waiting for a usable clock
    kArming,        ///< The switch has the schedules, their start is awaited
    kRunning,
    kDegraded,      ///< Full service with a reduced margin
    kSafeState,     ///< Only the safety class passes
    kFault          ///< The safe state could not be established
};

/// Findings that lead to kDegraded. One bit each.
struct Finding
{
    static constexpr u32 kHoldover     = 1U << 0U; ///< The clock runs without its source
    static constexpr u32 kRedundancy   = 1U << 1U; ///< A stream has lost a path
    static constexpr u32 kAuthFailures = 1U << 2U; ///< MACsec has rejected frames
    static constexpr u32 kFilterDrops  = 1U << 3U; ///< A sender exceeds its allowance
    static constexpr u32 kLateTick     = 1U << 4U; ///< Tick() was called too late
    static constexpr u32 kHardware     = 1U << 5U; ///< A check of the switch failed once
};

struct LogEntry
{
    u64               timeNs;
    OrchestratorState from;
    OrchestratorState to;
    ErrorCode         reason;
    u32               findings;
};

/**
 * @brief Brings the switch into operation and supervises it.
 *
 *        All functions are called from one task and take the time of a monotonic clock that
 *        nobody adjusts. No function blocks. The transitions are in docs/architecture.md.
 *
 *        kSafeState is left only through Init(), after the cause has been examined. In
 *        kFault the integration must bring the vehicle function into its safe state by other
 *        means, because the switch does not follow any more.
 */
class TsnOrchestrator final
{
public:
    static constexpr std::size_t kLogSize = 64U;

    explicit TsnOrchestrator(SwitchHal& hal) noexcept
        : hal_(hal), clock_(hal), gates_(hal), frer_(hal)
    {
    }

    TsnOrchestrator(const TsnOrchestrator&)            = delete;
    TsnOrchestrator& operator=(const TsnOrchestrator&) = delete;

    /**
     * @brief Check the complete configuration and set up the switch. The switch is touched
     *        only if all checks have passed. Not permitted while the backbone is running.
     */
    TSN_NODISCARD Status Init(const OrchestratorConfig& config, u64 nowNs) noexcept;

    /// Set up a MACsec channel, between Init() and Start(). The key is not stored here.
    TSN_NODISCARD Status AddMacsecChannel(const MacsecChannelConfig& channel) noexcept;
    TSN_NODISCARD Status RotateMacsecKey(u8 channel, const MacsecKey& key) noexcept;

    TSN_NODISCARD Status Start(u64 nowNs) noexcept;

    /// Go to the safe state on request.
    TSN_NODISCARD Status Stop(u64 nowNs) noexcept;

    /**
     * @brief Supervision, to be called periodically.
     * @return The reason in kSafeState and kFault, otherwise kOk.
     */
    TSN_NODISCARD Status Tick(u64 nowNs) noexcept;

    /// Change the schedule of a port during operation, see GateControlManager::Update().
    /// Permitted in kRunning.
    TSN_NODISCARD Status UpdateSchedule(const PortConfig& config, u64 nowNs) noexcept;

    TSN_NODISCARD Status OnSync(const SyncMeasurement& sync, u64 nowNs) noexcept;
    TSN_NODISCARD Status OnPdelay(const PdelayMeasurement& pdelay) noexcept;

    /// See FrerManager::Accept(). Works in the safe state as well.
    TSN_NODISCARD Status OnFrame(u16 handle, u16 sequenceNumber, u8 path, u64 nowNs,
                                               bool& pass) noexcept;

    OrchestratorState         State() const noexcept { return state_; }
    ErrorCode                 Reason() const noexcept { return reason_; }
    u32                       Findings() const noexcept { return findings_; }
    const PtpClockManager&    Clock() const noexcept { return clock_; }
    const GateControlManager& Gates() const noexcept { return gates_; }
    const FrerManager&        Redundancy() const noexcept { return frer_; }

    /// Number of entries in the log. The oldest entry has the index 0.
    std::size_t               LogCount() const noexcept { return logCount_; }
    TSN_NODISCARD Status GetLogEntry(std::size_t index, LogEntry& entry) const noexcept;

private:
    TSN_NODISCARD Status CheckPorts(const OrchestratorConfig& config) noexcept;
    TSN_NODISCARD Status CheckConfig(const OrchestratorConfig& config) noexcept;
    TSN_NODISCARD Status SetUpSwitch(const OrchestratorConfig& config, u64 nowNs) noexcept;
    TSN_NODISCARD Status ActivateSchedules(u64 nowNs) noexcept;

    void WhileSynchronising(u64 nowNs) noexcept;
    void WhileArming(u64 nowNs) noexcept;
    void WhileOperating(u64 nowNs) noexcept;
    void WhileSafe(u64 nowNs) noexcept;

    /// Checks of the switch, once per check period.
    void CheckSwitch(u64 nowNs) noexcept;
    void CheckCounters() noexcept;
    bool ReadIncrease(Status read, u64 value, u64& before, u32 limit) noexcept;

    void Change(OrchestratorState to, ErrorCode reason, u64 nowNs) noexcept;
    void EnterSafeState(ErrorCode reason, u64 nowNs) noexcept;
    bool RequestSafeSchedules(u64 nowNs) noexcept;
    bool IsOperating() const noexcept;
    void NoteHardware(Status status) noexcept;

    struct Counted
    {
        u16 id;
        u64 before;
    };

    SwitchHal&         hal_;
    PtpClockManager    clock_;
    GateControlManager gates_;
    FrerManager        frer_;

    OrchestratorState state_ { OrchestratorState::kUninitialised };
    ErrorCode         reason_ { ErrorCode::kOk };
    u32               findings_ { 0U };

    std::array<u8, kMaxSwitchPorts>         ports_ {};
    std::array<Counted, kMaxMacsecChannels> channels_ {};
    std::array<Counted, kMaxStreamFilters>  filters_ {};
    std::size_t                             portCount_ { 0U };
    std::size_t                             channelCount_ { 0U };
    std::size_t                             filterCount_ { 0U };

    u64 startTimeoutNs_ { 0U };
    u64 activationLeadNs_ { 0U };
    u64 checkPeriodNs_ { 0U };
    u64 maxTickGapNs_ { 0U };
    u64 recoveryTimeNs_ { 0U };
    u32 maxAuthFailures_ { 0U };
    u32 maxFilterDrops_ { 0U };
    u8  confirmCount_ { 0U };

    u64         startedAtNs_ { 0U };
    u64         lastTickNs_ { 0U };
    u64         lastCheckNs_ { 0U };
    u64         lastFindingNs_ { 0U };
    std::size_t nextPort_ { 0U };
    u32         counterFindings_ { 0U }; ///< Findings of the last check of the counters
    ErrorCode   lastFailure_ { ErrorCode::kOk };
    bool        failed_ { false };       ///< A call to the switch failed since the last check
    u8          failures_ { 0U };        ///< Check periods in a row with a failure
    u32         safeRequested_ { 0U };   ///< One bit per port that has accepted the safe schedule

    std::array<LogEntry, kLogSize> log_ {};
    std::size_t                    logNext_ { 0U };
    std::size_t                    logCount_ { 0U };
};

} // namespace tsn
} // namespace norxs

#endif // NORXS_TSN_ORCHESTRATOR_HPP
