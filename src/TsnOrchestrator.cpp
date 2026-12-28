// SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
// SPDX-FileCopyrightText: (c) 2026 norxs Technology LLC <contact@norxs.com>
/**
 * =====================================================================================
 * @file        TsnOrchestrator.cpp
 * @brief       Implementation of the start-up, the supervision and the safe state.
 * @project     Deterministic TSN Zonal Backbone
 * @standards   AUTOSAR C++14, IEEE 802.1Q, IEEE 802.1AS, IEEE 802.1CB, IEEE 802.1AE
 * @author      norxs-lab
 * @copyright   (c) 2026 norxs Technology LLC. All rights reserved.
 * =====================================================================================
 */

#include "norxs/tsn/TsnOrchestrator.hpp"

namespace norxs {
namespace tsn {

namespace {

constexpr u16 kMaxVlanId       = 4094U;
constexpr u8  kMaxConfirmCount = 16U;

/// Limit for all configured times. It keeps sums of times below 2^64.
constexpr u64 kMaxTimeNs = 3600ULL * kNsPerSecond;

constexpr bool IsUsableTime(u64 timeNs) noexcept
{
    return (timeNs != 0ULL) && (timeNs <= kMaxTimeNs);
}

Status CheckFilter(const StreamFilter& filter) noexcept
{
    const bool valid = (filter.maxFrameBytes != 0U) && (filter.maxFrameBytes <= kMaxFrameBytes)
                       && (filter.rateKbps != 0U) && (filter.burstBytes >= filter.maxFrameBytes)
                       && (filter.vlanId <= kMaxVlanId);
    return valid ? Status::Ok() : Status::Err(ErrorCode::kInvalidArgument);
}

/// Check every entry of a table, and that no handle occurs twice.
template <typename Table, typename Check>
Status CheckEntries(const Table& table, std::size_t count, Check check) noexcept
{
    for (std::size_t i = 0U; i < count; ++i)
    {
        TSN_RETURN_IF_ERR(check(table[i]));
        for (std::size_t other = 0U; other < i; ++other)
        {
            if (table[other].handle == table[i].handle)
            {
                return Status::Err(ErrorCode::kInvalidArgument);
            }
        }
    }
    return Status::Ok();
}

} // namespace

// ─── Start-up ────────────────────────────────────────────────────────────────

Status TsnOrchestrator::CheckPorts(const OrchestratorConfig& config) noexcept
{
    u32 used = 0U;
    for (std::size_t i = 0U; i < config.portCount; ++i)
    {
        DelayBounds bounds {};
        const u8    port = config.ports[i].port;
        TSN_RETURN_IF_ERR(gates_.Validate(config.ports[i], bounds));
        if ((port >= hal_.PortCount()) || ((used & (1U << port)) != 0U))
        {
            return Status::Err(ErrorCode::kInvalidArgument);
        }
        used |= 1U << port;
    }
    return Status::Ok();
}

Status TsnOrchestrator::CheckConfig(const OrchestratorConfig& config) noexcept
{
    const bool countsValid = (config.portCount != 0U) && (config.portCount <= kMaxSwitchPorts)
                             && (config.streamCount <= kMaxFrerStreams)
                             && (config.filterCount <= kMaxStreamFilters)
                             && (config.confirmCount != 0U)
                             && (config.confirmCount <= kMaxConfirmCount);
    const bool timesValid = IsUsableTime(config.startTimeoutNs)
                            && IsUsableTime(config.activationLeadNs)
                            && IsUsableTime(config.checkPeriodNs)
                            && IsUsableTime(config.maxTickGapNs)
                            && IsUsableTime(config.recoveryTimeNs);
    if ((!countsValid) || (!timesValid))
    {
        return Status::Err(ErrorCode::kInvalidArgument);
    }
    TSN_RETURN_IF_ERR(PtpClockManager::Check(config.ptp));
    TSN_RETURN_IF_ERR(CheckPorts(config));
    TSN_RETURN_IF_ERR(CheckEntries(config.streams, config.streamCount, &FrerManager::Check));
    return CheckEntries(config.filters, config.filterCount, &CheckFilter);
}

Status TsnOrchestrator::SetUpSwitch(const OrchestratorConfig& config, u64 nowNs) noexcept
{
    TSN_RETURN_IF_ERR(hal_.Init());
    TSN_RETURN_IF_ERR(clock_.Init(config.ptp));
    for (std::size_t i = 0U; i < config.portCount; ++i)
    {
        TSN_RETURN_IF_ERR(gates_.Prepare(config.ports[i]));
    }
    for (std::size_t i = 0U; i < config.filterCount; ++i)
    {
        TSN_RETURN_IF_ERR(hal_.SetStreamFilter(config.filters[i]));
        filters_[i] = Counted { config.filters[i].handle, 0ULL };
    }
    filterCount_ = config.filterCount;
    for (std::size_t i = 0U; i < config.streamCount; ++i)
    {
        TSN_RETURN_IF_ERR(frer_.Register(config.streams[i], nowNs));
    }
    return Status::Ok();
}

Status TsnOrchestrator::Init(const OrchestratorConfig& config, u64 nowNs) noexcept
{
    if (IsOperating() || (state_ == OrchestratorState::kSynchronising)
        || (state_ == OrchestratorState::kArming))
    {
        return Status::Err(ErrorCode::kNotPermitted);
    }
    // A rejected configuration leaves everything as it is, also the safe state.
    TSN_RETURN_IF_ERR(CheckConfig(config));

    gates_.Reset();
    frer_.Reset();
    portCount_    = config.portCount;
    channelCount_ = 0U;
    filterCount_  = 0U;
    for (std::size_t i = 0U; i < portCount_; ++i)
    {
        ports_[i] = config.ports[i].port;
    }
    startTimeoutNs_   = config.startTimeoutNs;
    activationLeadNs_ = config.activationLeadNs;
    checkPeriodNs_    = config.checkPeriodNs;
    maxTickGapNs_     = config.maxTickGapNs;
    recoveryTimeNs_   = config.recoveryTimeNs;
    confirmCount_     = config.confirmCount;
    maxAuthFailures_  = config.maxAuthFailures;
    maxFilterDrops_   = config.maxFilterDrops;
    findings_         = 0U;
    counterFindings_  = 0U;
    failed_           = false;
    failures_         = 0U;
    nextPort_         = 0U;

    const Status setUp = SetUpSwitch(config, nowNs);
    Change(setUp.IsOk() ? OrchestratorState::kReady : OrchestratorState::kUninitialised,
           setUp.Error(), nowNs);
    return setUp;
}

Status TsnOrchestrator::AddMacsecChannel(const MacsecChannelConfig& channel) noexcept
{
    if (state_ != OrchestratorState::kReady)
    {
        return Status::Err(ErrorCode::kNotPermitted);
    }
    if (channel.channel >= kMaxMacsecChannels)
    {
        return Status::Err(ErrorCode::kInvalidArgument);
    }
    for (std::size_t i = 0U; i < channelCount_; ++i)
    {
        if (channels_[i].id == channel.channel)
        {
            return Status::Err(ErrorCode::kInvalidArgument);
        }
    }
    TSN_RETURN_IF_ERR(hal_.ConfigureMacsec(channel));
    channels_[channelCount_] = Counted { channel.channel, 0ULL };
    ++channelCount_;
    return Status::Ok();
}

Status TsnOrchestrator::RotateMacsecKey(u8 channel, const MacsecKey& key) noexcept
{
    for (std::size_t i = 0U; i < channelCount_; ++i)
    {
        if (channels_[i].id == channel)
        {
            return hal_.RotateMacsecKey(channel, key);
        }
    }
    return Status::Err(ErrorCode::kInvalidArgument);
}

Status TsnOrchestrator::Start(u64 nowNs) noexcept
{
    if (state_ != OrchestratorState::kReady)
    {
        return Status::Err(ErrorCode::kNotPermitted);
    }
    startedAtNs_ = nowNs;
    lastTickNs_  = nowNs;
    lastCheckNs_ = nowNs;
    Change(OrchestratorState::kSynchronising, ErrorCode::kOk, nowNs);
    return Status::Ok();
}

Status TsnOrchestrator::Stop(u64 nowNs) noexcept
{
    if ((state_ == OrchestratorState::kUninitialised) || (state_ == OrchestratorState::kSafeState)
        || (state_ == OrchestratorState::kFault))
    {
        return Status::Err(ErrorCode::kNotPermitted);
    }
    EnterSafeState(ErrorCode::kOk, nowNs);
    return Status::Ok();
}

// ─── Inputs ──────────────────────────────────────────────────────────────────

Status TsnOrchestrator::OnSync(const SyncMeasurement& sync, u64 nowNs) noexcept
{
    const Status status = clock_.OnSync(sync, nowNs);
    NoteHardware(status);
    return status;
}

Status TsnOrchestrator::OnPdelay(const PdelayMeasurement& pdelay) noexcept
{
    return clock_.OnPdelay(pdelay);
}

Status TsnOrchestrator::OnFrame(u16 handle, u16 sequenceNumber, u8 path, u64 nowNs,
                                bool& pass) noexcept
{
    return frer_.Accept(handle, sequenceNumber, path, nowNs, pass);
}

Status TsnOrchestrator::UpdateSchedule(const PortConfig& config, u64 nowNs) noexcept
{
    if (state_ != OrchestratorState::kRunning)
    {
        return Status::Err(ErrorCode::kNotPermitted);
    }
    return gates_.Update(config, activationLeadNs_, nowNs);
}

// ─── Supervision ─────────────────────────────────────────────────────────────

Status TsnOrchestrator::Tick(u64 nowNs) noexcept
{
    if ((state_ == OrchestratorState::kUninitialised) || (state_ == OrchestratorState::kReady))
    {
        return Status::Err(ErrorCode::kNotInitialised);
    }
    const bool stoppedBefore =
        (state_ == OrchestratorState::kSafeState) || (state_ == OrchestratorState::kFault);
    if ((!stoppedBefore) && (nowNs < lastTickNs_))
    {
        // Without a monotonic time, no timeout works.
        EnterSafeState(ErrorCode::kInvalidArgument, nowNs);
    }
    else if (!stoppedBefore)
    {
        // The errors of the clock show in its state. Those of the switch are counted.
        NoteHardware(clock_.Tick(nowNs));
    }
    else
    {
        // The safe state does not need the clock.
    }
    switch (state_)
    {
    case OrchestratorState::kSynchronising:
        WhileSynchronising(nowNs);
        break;
    case OrchestratorState::kArming:
        WhileArming(nowNs);
        break;
    case OrchestratorState::kRunning:
    case OrchestratorState::kDegraded:
        WhileOperating(nowNs);
        break;
    case OrchestratorState::kSafeState:
        WhileSafe(nowNs);
        break;
    default:
        break; // kFault: the switch does not follow, nothing is tried any more.
    }
    lastTickNs_ = nowNs;

    const bool stopped =
        (state_ == OrchestratorState::kSafeState) || (state_ == OrchestratorState::kFault);
    return (stopped && (reason_ != ErrorCode::kOk)) ? Status::Err(reason_) : Status::Ok();
}

/// Every error counts that is not known to have another cause.
void TsnOrchestrator::NoteHardware(Status status) noexcept
{
    switch (status.Error())
    {
    case ErrorCode::kOk:
    case ErrorCode::kSwapPending:
    case ErrorCode::kSampleRejected:
    case ErrorCode::kHoldoverExpired:
    case ErrorCode::kRedundancyLost:
    case ErrorCode::kNotInitialised:
    case ErrorCode::kNotPermitted:
        break;
    default:
        failed_      = true;
        lastFailure_ = status.Error();
        break;
    }
}

void TsnOrchestrator::WhileSynchronising(u64 nowNs) noexcept
{
    if (clock_.TimeValid())
    {
        const Status activated = ActivateSchedules(nowNs);
        if (activated.IsOk())
        {
            Change(OrchestratorState::kArming, ErrorCode::kOk, nowNs);
        }
        else
        {
            EnterSafeState(activated.Error(), nowNs);
        }
    }
    else if (ElapsedNs(nowNs, startedAtNs_) > startTimeoutNs_)
    {
        EnterSafeState(ErrorCode::kNotSynchronised, nowNs);
    }
    else
    {
        // The next measurements are awaited.
    }
}

Status TsnOrchestrator::ActivateSchedules(u64 nowNs) noexcept
{
    for (std::size_t i = 0U; i < portCount_; ++i)
    {
        TSN_RETURN_IF_ERR(gates_.Activate(ports_[i], activationLeadNs_, nowNs));
    }
    return Status::Ok();
}

void TsnOrchestrator::WhileArming(u64 nowNs) noexcept
{
    if (!clock_.TimeValid())
    {
        EnterSafeState(ErrorCode::kNotSynchronised, nowNs);
        return;
    }
    bool waiting = false;
    for (std::size_t i = 0U; i < portCount_; ++i)
    {
        if (gates_.IsPending(ports_[i]))
        {
            const Status polled = gates_.Poll(ports_[i], nowNs);
            if (polled.Error() == ErrorCode::kSwapPending)
            {
                waiting = true;
            }
            else if (polled.IsError())
            {
                EnterSafeState(polled.Error(), nowNs);
                return;
            }
            else
            {
                // The port runs its schedule.
            }
        }
    }
    if (!waiting)
    {
        // The senders could not deliver before. Their supervision starts now.
        frer_.RestartSupervision(nowNs);
        lastCheckNs_ = nowNs;
        failed_      = false;
        CheckCounters();
        counterFindings_ = 0U;
        Change(OrchestratorState::kRunning, ErrorCode::kOk, nowNs);
    }
}

void TsnOrchestrator::WhileOperating(u64 nowNs) noexcept
{
    if (!clock_.TimeValid())
    {
        EnterSafeState(ErrorCode::kHoldoverExpired, nowNs);
        return;
    }
    const Status redundancy = frer_.Tick(nowNs);
    NoteHardware(redundancy);
    if (ElapsedNs(nowNs, lastCheckNs_) >= checkPeriodNs_)
    {
        CheckSwitch(nowNs);
        if (failures_ >= confirmCount_)
        {
            EnterSafeState(lastFailure_, nowNs);
            return;
        }
    }

    findings_ = counterFindings_;
    findings_ |= (clock_.State() == PtpState::kHoldover) ? Finding::kHoldover : 0U;
    findings_ |= (redundancy.Error() == ErrorCode::kRedundancyLost) ? Finding::kRedundancy : 0U;
    findings_ |= (ElapsedNs(nowNs, lastTickNs_) > maxTickGapNs_) ? Finding::kLateTick : 0U;
    findings_ |= (failed_ || (failures_ != 0U)) ? Finding::kHardware : 0U;
    if (findings_ != 0U)
    {
        lastFindingNs_ = nowNs;
        if (state_ == OrchestratorState::kRunning)
        {
            Change(OrchestratorState::kDegraded, ErrorCode::kOk, nowNs);
        }
    }
    else if ((state_ == OrchestratorState::kDegraded)
             && (ElapsedNs(nowNs, lastFindingNs_) >= recoveryTimeNs_))
    {
        Change(OrchestratorState::kRunning, ErrorCode::kOk, nowNs);
    }
    else
    {
        // No change.
    }
}

void TsnOrchestrator::CheckSwitch(u64 nowNs) noexcept
{
    lastCheckNs_ = nowNs;

    // One port per period. A port with a failure is checked again in the next period.
    const u8     port   = ports_[nextPort_];
    const Status status = gates_.IsPending(port) ? gates_.Poll(port, nowNs) : gates_.Verify(port);
    if (status.IsOk() || (status.Error() == ErrorCode::kSwapPending))
    {
        nextPort_ = (nextPort_ + 1U) % portCount_;
    }
    NoteHardware(status);
    CheckCounters();

    failures_ = failed_ ? static_cast<u8>(failures_ + 1U) : static_cast<u8>(0U);
    failed_   = false;
}

void TsnOrchestrator::CheckCounters() noexcept
{
    counterFindings_ = 0U;
    for (std::size_t i = 0U; i < channelCount_; ++i)
    {
        u64          value = 0ULL;
        const Status read  = hal_.GetMacsecAuthFailures(static_cast<u8>(channels_[i].id), value);
        if (ReadIncrease(read, value, channels_[i].before, maxAuthFailures_))
        {
            counterFindings_ |= Finding::kAuthFailures;
        }
    }
    for (std::size_t i = 0U; i < filterCount_; ++i)
    {
        u64          value = 0ULL;
        const Status read  = hal_.GetStreamDrops(filters_[i].id, value);
        if (ReadIncrease(read, value, filters_[i].before, maxFilterDrops_))
        {
            counterFindings_ |= Finding::kFilterDrops;
        }
    }
}

bool TsnOrchestrator::ReadIncrease(Status read, u64 value, u64& before, u32 limit) noexcept
{
    if (read.IsError())
    {
        NoteHardware(read);
        return false;
    }
    // A smaller value means that the counter started again.
    const u64 increase = (value >= before) ? (value - before) : value;
    before             = value;
    return increase > limit;
}

// ─── Safe state ──────────────────────────────────────────────────────────────

void TsnOrchestrator::EnterSafeState(ErrorCode reason, u64 nowNs) noexcept
{
    safeRequested_ = 0U;
    failures_      = 0U;
    failed_        = false;
    lastCheckNs_   = nowNs;
    Change(OrchestratorState::kSafeState, reason, nowNs);
    if (!RequestSafeSchedules(nowNs))
    {
        failures_ = 1U;
    }
}

/// Hand the safe schedule to all ports that have not accepted it. A failing port does not
/// keep the others from being tried.
bool TsnOrchestrator::RequestSafeSchedules(u64 nowNs) noexcept
{
    bool accepted = true;
    for (std::size_t i = 0U; i < portCount_; ++i)
    {
        const u32 bit = 1U << i;
        if ((safeRequested_ & bit) == 0U)
        {
            if (gates_.ActivateSafeSchedule(ports_[i], activationLeadNs_, nowNs).IsOk())
            {
                safeRequested_ |= bit;
            }
            else
            {
                accepted = false;
            }
        }
    }
    return accepted;
}

void TsnOrchestrator::WhileSafe(u64 nowNs) noexcept
{
    bool good = RequestSafeSchedules(nowNs);
    bool all  = good;
    for (std::size_t i = 0U; i < portCount_; ++i)
    {
        const u32  bit    = 1U << i;
        const u8   port   = ports_[i];
        const bool polled = ((safeRequested_ & bit) != 0U) && gates_.IsPending(port);
        const bool due    = (i == nextPort_) && (ElapsedNs(nowNs, lastCheckNs_) >= checkPeriodNs_)
                         && gates_.IsActive(port);
        Status     status = Status::Ok();
        if (polled)
        {
            status = gates_.Poll(port, nowNs);
        }
        else if (due)
        {
            lastCheckNs_ = nowNs;
            nextPort_    = (nextPort_ + 1U) % portCount_;
            status       = gates_.Verify(port);
        }
        else
        {
            // Nothing to do for this port.
        }
        if (status.Error() == ErrorCode::kSwapPending)
        {
            all = false;
        }
        else if (status.IsError())
        {
            // Hand the schedule over again.
            safeRequested_ &= ~bit;
            good = false;
        }
        else
        {
            // The port is as it should be.
        }
    }
    if (!good)
    {
        ++failures_;
        if (failures_ > confirmCount_)
        {
            Change(OrchestratorState::kFault, reason_, nowNs);
        }
    }
    else if (all)
    {
        failures_ = 0U;
    }
    else
    {
        // The change is awaited.
    }
}

// ─── State and log ───────────────────────────────────────────────────────────

bool TsnOrchestrator::IsOperating() const noexcept
{
    return (state_ == OrchestratorState::kRunning) || (state_ == OrchestratorState::kDegraded);
}

void TsnOrchestrator::Change(OrchestratorState to, ErrorCode reason, u64 nowNs) noexcept
{
    log_[logNext_] = LogEntry { nowNs, state_, to, reason, findings_ };
    logNext_       = (logNext_ + 1U) % kLogSize;
    logCount_ += (logCount_ < kLogSize) ? 1U : 0U;
    state_  = to;
    reason_ = reason;
}

Status TsnOrchestrator::GetLogEntry(std::size_t index, LogEntry& entry) const noexcept
{
    if (index >= logCount_)
    {
        return Status::Err(ErrorCode::kInvalidArgument);
    }
    entry = log_[((logNext_ + kLogSize) - logCount_ + index) % kLogSize];
    return Status::Ok();
}

} // namespace tsn
} // namespace norxs
