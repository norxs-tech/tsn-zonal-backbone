// SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
// SPDX-FileCopyrightText: (c) 2026 norxs Technology LLC <contact@norxs.com>
/**
 * =====================================================================================
 * @file        FrerManager.cpp
 * @brief       Implementation of the sequence recovery and of the path supervision.
 * @project     Deterministic TSN Zonal Backbone
 * @standards   AUTOSAR C++14, IEEE 802.1CB
 * @author      norxs-lab
 * @copyright   (c) 2026 norxs Technology LLC. All rights reserved.
 * =====================================================================================
 */

#include "norxs/tsn/FrerManager.hpp"

namespace norxs {
namespace tsn {

namespace {

constexpr u8  kMinHistory          = 2U;
constexpr u8  kMaxHistory          = 64U;
constexpr u8  kMinPaths            = 2U;
constexpr u16 kMaxVlanId           = 4094U;
constexpr u32 kHalfOfSequenceRange = 0x8000U;

} // namespace

// ─── Sequence numbers ────────────────────────────────────────────────────────

void SequenceRecovery::Reset(u8 historyLength, u32 resetTimeoutNs, u64 nowNs) noexcept
{
    history_        = 0ULL;
    acceptedAtNs_   = nowNs;
    counters_       = FrerCounters {};
    resetTimeoutNs_ = resetTimeoutNs;
    known_          = 0U;
    latest_         = 0U;
    length_         = historyLength;
    takeAny_        = true;
}

bool SequenceRecovery::Accept(u16 sequenceNumber, u64 nowNs) noexcept
{
    if (ElapsedNs(nowNs, acceptedAtNs_) >= resetTimeoutNs_)
    {
        takeAny_ = true;
    }
    if (takeAny_)
    {
        takeAny_ = false;
        latest_  = sequenceNumber;
        history_ = 1ULL;
        known_   = 1U;
    }
    else
    {
        // Distance modulo 65536: less than half of the range is ahead, the rest is behind.
        const u32 ahead    = static_cast<u16>(sequenceNumber - latest_);
        const u32 behind   = static_cast<u16>(latest_ - sequenceNumber);
        const u32 distance = (ahead < kHalfOfSequenceRange) ? ahead : behind;
        if (distance >= length_)
        {
            ++counters_.rogue;
            return false;
        }
        if ((ahead != 0U) && (ahead < kHalfOfSequenceRange))
        {
            counters_.outOfOrder += (ahead != 1U) ? 1ULL : 0ULL;
            Advance(ahead);
            latest_ = sequenceNumber;
        }
        else
        {
            const u64 bit = 1ULL << behind;
            if ((history_ & bit) != 0ULL)
            {
                ++counters_.discarded;
                return false;
            }
            history_ |= bit;
            ++counters_.outOfOrder;
        }
    }
    ++counters_.passed;
    acceptedAtNs_ = nowNs;
    return true;
}

void SequenceRecovery::Advance(u32 steps) noexcept
{
    const u64 oldest = 1ULL << (length_ - 1U);
    for (u32 i = 0U; i < steps; ++i)
    {
        // A number that leaves the history without a copy is lost.
        if ((known_ >= length_) && ((history_ & oldest) == 0ULL))
        {
            ++counters_.lost;
        }
        history_ <<= 1U;
        known_ += (known_ < length_) ? 1U : 0U;
    }
    history_ |= 1ULL;
}

// ─── Table of the streams ────────────────────────────────────────────────────

void FrerManager::Reset() noexcept
{
    count_ = 0U;
}

const FrerManager::Stream* FrerManager::Find(u16 handle) const noexcept
{
    for (std::size_t i = 0U; i < count_; ++i)
    {
        if (streams_[i].entry.handle == handle)
        {
            return &streams_[i];
        }
    }
    return nullptr;
}

FrerManager::Stream* FrerManager::Find(u16 handle) noexcept
{
    for (std::size_t i = 0U; i < count_; ++i)
    {
        if (streams_[i].entry.handle == handle)
        {
            return &streams_[i];
        }
    }
    return nullptr;
}

Status FrerManager::Check(const FrerStreamEntry& entry) noexcept
{
    const bool pathsValid   = (entry.paths >= kMinPaths) && (entry.paths <= kMaxFrerPaths);
    const bool historyValid = (entry.historyLength >= kMinHistory)
                              && (entry.historyLength <= kMaxHistory);
    const bool timesValid   = (entry.resetTimeoutNs != 0U) && (entry.pathTimeoutNs != 0U)
                              && (entry.testPeriodNs != 0U);
    return (pathsValid && historyValid && timesValid && (entry.vlanId <= kMaxVlanId))
               ? Status::Ok()
               : Status::Err(ErrorCode::kInvalidArgument);
}

Status FrerManager::Register(const FrerStreamEntry& entry, u64 nowNs) noexcept
{
    TSN_RETURN_IF_ERR(Check(entry));
    if (Find(entry.handle) != nullptr)
    {
        return Status::Err(ErrorCode::kInvalidArgument);
    }
    if (count_ >= kMaxFrerStreams)
    {
        return Status::Err(ErrorCode::kTableFull);
    }
    TSN_RETURN_IF_ERR(hal_.RegisterFrerStream(entry));

    Stream& stream = streams_[count_];
    stream.entry   = entry;
    stream.recovery.Reset(entry.historyLength, entry.resetTimeoutNs, nowNs);
    stream.seenAtNs.fill(nowNs);
    stream.testStartedNs   = nowNs;
    stream.passedBefore    = 0ULL;
    stream.discardedBefore = 0ULL;
    stream.copiesMissing   = false;
    ++count_;
    return Status::Ok();
}

Status FrerManager::Deregister(u16 handle) noexcept
{
    Stream* const stream = Find(handle);
    if (stream == nullptr)
    {
        return Status::Err(ErrorCode::kStreamUnknown);
    }
    TSN_RETURN_IF_ERR(hal_.DeregisterFrerStream(handle));
    --count_;
    *stream = streams_[count_];
    return Status::Ok();
}

u16 FrerManager::HandleAt(std::size_t index) const noexcept
{
    return (index < count_) ? streams_[index].entry.handle : static_cast<u16>(0U);
}

// ─── Frames ──────────────────────────────────────────────────────────────────

Status FrerManager::Accept(u16 handle, u16 sequenceNumber, u8 path, u64 nowNs, bool& pass) noexcept
{
    pass                 = false;
    Stream* const stream = Find(handle);
    if (stream == nullptr)
    {
        return Status::Err(ErrorCode::kStreamUnknown);
    }
    if (stream->entry.recoveryInSwitch || (path >= stream->entry.paths))
    {
        return Status::Err(ErrorCode::kInvalidArgument);
    }
    const u64 rogueBefore = stream->recovery.Counters().rogue;
    pass                  = stream->recovery.Accept(sequenceNumber, nowNs);
    // A path that delivers only numbers outside the window is of no use.
    if (stream->recovery.Counters().rogue == rogueBefore)
    {
        stream->seenAtNs[path] = nowNs;
    }
    return Status::Ok();
}

// ─── Supervision ─────────────────────────────────────────────────────────────

void FrerManager::RestartSupervision(u64 nowNs) noexcept
{
    for (std::size_t i = 0U; i < count_; ++i)
    {
        streams_[i].seenAtNs.fill(nowNs);
        streams_[i].testStartedNs = nowNs;
        streams_[i].copiesMissing = false;
    }
}

Status FrerManager::Tick(u64 nowNs) noexcept
{
    Status result = Status::Ok();
    for (std::size_t i = 0U; i < count_; ++i)
    {
        Stream& stream = streams_[i];
        if (ElapsedNs(nowNs, stream.testStartedNs) >= stream.entry.testPeriodNs)
        {
            const Status tested = TestCopies(stream, nowNs);
            if (tested.IsError())
            {
                result = tested;
            }
        }
        if (result.IsOk() && (stream.copiesMissing || (SilentPathsOf(stream, nowNs) != 0U)))
        {
            result = Status::Err(ErrorCode::kRedundancyLost);
        }
    }
    return result;
}

Status FrerManager::TestCopies(Stream& stream, u64 nowNs) noexcept
{
    FrerCounters counters = stream.recovery.Counters();
    if (stream.entry.recoveryInSwitch)
    {
        TSN_RETURN_IF_ERR(hal_.GetFrerCounters(stream.entry.handle, counters));
    }
    const u64 passed    = counters.passed - stream.passedBefore;
    const u64 discarded = counters.discarded - stream.discardedBefore;
    // A counter that runs backwards has been reset in the switch: start a new period.
    if ((counters.passed >= stream.passedBefore) && (counters.discarded >= stream.discardedBefore))
    {
        // Every frame that is handed on has one copy less than there are paths. Too many
        // copies are as suspicious as missing ones.
        const u64 expected   = passed * (stream.entry.paths - 1ULL);
        const u64 difference = (expected > discarded) ? (expected - discarded)
                                                      : (discarded - expected);
        stream.copiesMissing = (difference > stream.entry.maxMissingCopies)
                               || (passed < stream.entry.minFramesPerTest);
    }
    stream.passedBefore    = counters.passed;
    stream.discardedBefore = counters.discarded;
    stream.testStartedNs   = nowNs;
    return Status::Ok();
}

u8 FrerManager::SilentPathsOf(const Stream& stream, u64 nowNs) const noexcept
{
    u8 silent = 0U;
    // For a sporadic stream, silence is no sign of a fault. The test of the copies covers it.
    if ((!stream.entry.recoveryInSwitch) && (stream.entry.minFramesPerTest != 0U))
    {
        for (u8 path = 0U; path < stream.entry.paths; ++path)
        {
            if (ElapsedNs(nowNs, stream.seenAtNs[path]) > stream.entry.pathTimeoutNs)
            {
                silent = static_cast<u8>(silent | (1U << path));
            }
        }
    }
    return silent;
}

u8 FrerManager::SilentPaths(u16 handle, u64 nowNs) const noexcept
{
    const Stream* const stream = Find(handle);
    return (stream != nullptr) ? SilentPathsOf(*stream, nowNs) : static_cast<u8>(0U);
}

bool FrerManager::IsRedundant(u16 handle, u64 nowNs) const noexcept
{
    const Stream* const stream = Find(handle);
    return (stream != nullptr) && (!stream->copiesMissing) && (SilentPathsOf(*stream, nowNs) == 0U);
}

Status FrerManager::GetCounters(u16 handle, FrerCounters& counters) const noexcept
{
    const Stream* const stream = Find(handle);
    if (stream == nullptr)
    {
        return Status::Err(ErrorCode::kStreamUnknown);
    }
    if (stream->entry.recoveryInSwitch)
    {
        return hal_.GetFrerCounters(handle, counters);
    }
    counters = stream->recovery.Counters();
    return Status::Ok();
}

} // namespace tsn
} // namespace norxs
