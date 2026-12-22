// SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
// SPDX-FileCopyrightText: (c) 2026 norxs Technology LLC <contact@norxs.com>
/**
 * =====================================================================================
 * @file        TsnTypes.hpp
 * @brief       Types, limits and error codes of the stack. Every buffer has its size at
 *              compile time.
 * @project     Deterministic TSN Zonal Backbone
 * @standards   AUTOSAR C++14, IEEE 802.1Q, IEEE 802.1AS, IEEE 802.1CB
 * @author      norxs-lab
 * @copyright   (c) 2026 norxs Technology LLC. All rights reserved.
 * =====================================================================================
 */

#ifndef NORXS_TSN_TYPES_HPP
#define NORXS_TSN_TYPES_HPP

#include <array>
#include <cstddef>
#include <cstdint>

namespace norxs {
namespace tsn {

using u8  = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using i32 = std::int32_t;
using i64 = std::int64_t;

// ─── Limits ──────────────────────────────────────────────────────────────────

static constexpr std::size_t kTrafficClasses    = 8U;
static constexpr std::size_t kMaxGclEntries     = 256U;
static constexpr std::size_t kMaxSwitchPorts    = 16U;
static constexpr std::size_t kMaxStreamFilters  = 128U;
static constexpr std::size_t kMaxFrerStreams    = 64U;
static constexpr std::size_t kMaxFrerPaths      = 8U;
static constexpr std::size_t kMaxMacsecChannels = 32U;

static constexpr u64 kNsPerSecond    = 1000000000ULL;
static constexpr u64 kMinCycleTimeNs = 100000ULL;
static constexpr u64 kMaxCycleTimeNs = kNsPerSecond;

/// Longest Ethernet frame with VLAN tag, preamble and interframe gap: 1542 bytes on the link.
static constexpr u32 kMaxFrameBytes = 1542U;

/// Class of the safety-relevant traffic. It has the highest priority.
static constexpr u8 kSafetyClass = 7U;

// ─── Errors ──────────────────────────────────────────────────────────────────

enum class ErrorCode : u16
{
    kOk = 0U,

    // Schedule
    kGclEmpty             = 100U,
    kGclTooManyEntries    = 101U,
    kCycleTimeTooShort    = 102U,
    kCycleTimeTooLong     = 103U,
    kZeroIntervalEntry    = 104U,
    kIntervalSumMismatch  = 105U,
    kSafetyWindowAbsent   = 106U, ///< No window that belongs to the safety class alone
    kSafetyWindowTooShort = 107U, ///< No such window holds the longest safety frame
    kDeadlineViolation    = 108U, ///< Worst-case delay above the deadline of a class
    kScheduleMismatch     = 109U, ///< The switch runs another schedule than the one applied

    // Switch
    kHalFailed            = 200U,
    kHalTimeout           = 201U,
    kSwapPending          = 202U, ///< The new schedule waits for its start time

    // Clock
    kNoGrandmaster        = 300U,
    kNotSynchronised      = 301U,
    kHoldoverExpired      = 302U,
    kSampleRejected       = 303U, ///< Measurement outside its plausible range

    // Redundancy
    kTableFull            = 400U,
    kStreamUnknown        = 401U,
    kRedundancyLost       = 402U, ///< A path delivers no copies, or a stream is silent

    // MACsec
    kMacsecAuthFailures   = 500U,

    // General
    kInvalidArgument      = 900U,
    kNotInitialised       = 901U,
    kNotPermitted         = 902U
};

/// The compiler reports a caller that ignores the result.
#define TSN_NODISCARD [[gnu::warn_unused_result]]

/// Outcome of an operation without a value.
class Status final
{
public:
    static constexpr Status Ok() noexcept { return Status(ErrorCode::kOk); }
    static constexpr Status Err(ErrorCode code) noexcept { return Status(code); }

    constexpr bool      IsOk() const noexcept { return code_ == ErrorCode::kOk; }
    constexpr bool      IsError() const noexcept { return code_ != ErrorCode::kOk; }
    constexpr ErrorCode Error() const noexcept { return code_; }

private:
    explicit constexpr Status(ErrorCode code) noexcept : code_(code) {}

    ErrorCode code_;
};

/// Return an error of expr to the caller.
#define TSN_RETURN_IF_ERR(expr)                                    \
    do                                                             \
    {                                                              \
        const ::norxs::tsn::Status status_of_expr = (expr);        \
        if (status_of_expr.IsError())                              \
        {                                                          \
            return status_of_expr;                                 \
        }                                                          \
    } while (false)

// ─── Time ────────────────────────────────────────────────────────────────────

/// Time of the network: 48 bits of seconds and the nanoseconds.
struct PtpTimestamp
{
    u64 seconds;
    u32 nanoseconds;
};

constexpr bool IsValid(const PtpTimestamp& time) noexcept
{
    return (time.nanoseconds < kNsPerSecond) && (time.seconds <= 0xFFFFFFFFFFFFULL);
}

/// Time from since to now, 0 if now is earlier.
constexpr u64 ElapsedNs(u64 now, u64 since) noexcept
{
    return (now > since) ? (now - since) : 0ULL;
}

// ─── Schedule (IEEE 802.1Qbv) ────────────────────────────────────────────────

/// One bit per traffic class, 1 = open.
using GateMask = u8;

static constexpr GateMask kAllOpen    = 0xFFU;
static constexpr GateMask kSafetyOnly = 0x80U;

struct GclEntry
{
    GateMask gates;
    u32      intervalNs;
};

struct ScheduleParams
{
    u64          cycleTimeNs;
    PtpTimestamp baseTime;   ///< Start of a cycle. A time in the past selects the phase
    u16          entryCount; ///< 1 to kMaxGclEntries
    std::array<GclEntry, kMaxGclEntries> gcl;
};

/**
 * Traffic of a class: at most burstBytes + rateKbps * time in any interval. Sizes are
 * sizes on the link, with preamble and interframe gap. A class without a declared burst
 * counts as unknown: no bound exists for the lower classes that share a window with it.
 */
struct TrafficEnvelope
{
    u32 maxFrameBytes; ///< 0 counts as kMaxFrameBytes
    u32 burstBytes;    ///< 0 for unknown
    u32 rateKbps;
    u64 deadlineNs;    ///< Limit for the delay at this port, 0 for none
};

using TrafficEnvelopes = std::array<TrafficEnvelope, kTrafficClasses>;

struct PortConfig
{
    u8               port;
    u32              linkMbps;
    TrafficEnvelopes traffic;
    ScheduleParams   schedule;
};

// ─── Redundant streams (IEEE 802.1CB) ────────────────────────────────────────

struct FrerStreamEntry
{
    u16                handle;
    std::array<u8, 6U> destinationMac;
    u16                vlanId;
    u8                 paths;            ///< 2 to kMaxFrerPaths
    bool               recoveryInSwitch; ///< true: the switch removes the copies
    u8                 historyLength;    ///< Sequence numbers that are remembered, 2 to 64
    u32                resetTimeoutNs;   ///< After this time without a frame, any number is new
    u32                pathTimeoutNs;    ///< Without a frame for this time, a path counts as silent
    u32                testPeriodNs;     ///< Interval of the check for missing copies
    u32                maxMissingCopies; ///< Tolerated number per interval
    u32                minFramesPerTest; ///< Expected frames per interval, 0 for a sporadic stream
};

struct FrerCounters
{
    u64 passed;     ///< Frames that were handed on
    u64 discarded;  ///< Copies that were removed
    u64 outOfOrder; ///< Passed frames whose number was not the next one
    u64 rogue;      ///< Frames with a number outside the window, not handed on
    u64 lost;       ///< Numbers of which no copy arrived
};

// ─── Ingress policing (IEEE 802.1Qci) ────────────────────────────────────────

struct StreamFilter
{
    u16                handle;
    std::array<u8, 6U> sourceMac; ///< All zero for any
    u16                vlanId;    ///< 0 for any
    u32                maxFrameBytes;
    u32                rateKbps;
    u32                burstBytes;
    bool               blockAfterViolation; ///< Drop everything after the first violation
};

} // namespace tsn
} // namespace norxs

#endif // NORXS_TSN_TYPES_HPP
