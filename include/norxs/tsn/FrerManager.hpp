// SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
// SPDX-FileCopyrightText: (c) 2026 norxs Technology LLC <contact@norxs.com>
/**
 * =====================================================================================
 * @file        FrerManager.hpp
 * @brief       Removal of redundant copies and supervision of the paths. The algorithm is
 *              the vector recovery algorithm of IEEE 802.1CB.
 * @project     Deterministic TSN Zonal Backbone
 * @standards   AUTOSAR C++14, IEEE 802.1CB
 * @author      norxs-lab
 * @copyright   (c) 2026 norxs Technology LLC. All rights reserved.
 * =====================================================================================
 */

#ifndef NORXS_TSN_FRER_MANAGER_HPP
#define NORXS_TSN_FRER_MANAGER_HPP

#include "SwitchHal.hpp"
#include "TsnTypes.hpp"

namespace norxs {
namespace tsn {

/// Sequence numbers of one stream. The number of a frame has 16 bits and wraps around.
class SequenceRecovery final
{
public:
    /// @param historyLength 2 to 64
    void Reset(u8 historyLength, u32 resetTimeoutNs, u64 nowNs) noexcept;

    /// @return true to hand the frame on, false to discard it.
    bool Accept(u16 sequenceNumber, u64 nowNs) noexcept;

    const FrerCounters& Counters() const noexcept { return counters_; }

private:
    void Advance(u32 steps) noexcept;

    u64          history_ { 0U }; ///< Bit n: the number latest_ - n has been handed on
    u64          acceptedAtNs_ { 0U };
    FrerCounters counters_ {};
    u32          resetTimeoutNs_ { 0U };
    u32          known_ { 0U };   ///< Numbers that the history covers since the last reset
    u16          latest_ { 0U };
    u8           length_ { 0U };
    bool         takeAny_ { true };
};

class FrerManager final
{
public:
    explicit FrerManager(SwitchHal& hal) noexcept : hal_(hal) {}

    FrerManager(const FrerManager&)            = delete;
    FrerManager& operator=(const FrerManager&) = delete;

    /// Forget all streams. The switch is not touched.
    void Reset() noexcept;

    /// Check of an entry, without an effect.
    TSN_NODISCARD static Status Check(const FrerStreamEntry& entry) noexcept;

    /// Register a stream here and in the switch.
    TSN_NODISCARD Status Register(const FrerStreamEntry& entry, u64 nowNs) noexcept;
    TSN_NODISCARD Status Deregister(u16 handle) noexcept;

    /**
     * @brief Decide on a frame of a stream whose copies are removed in software.
     * @param pass true if the frame is the first copy and shall be handed on. In case of an
     *             error it is false.
     */
    TSN_NODISCARD Status Accept(u16 handle, u16 sequenceNumber, u8 path, u64 nowNs,
                                              bool& pass) noexcept;

    /// Start the supervision of all streams anew, for example when the network starts.
    void RestartSupervision(u64 nowNs) noexcept;

    /**
     * @brief Supervise all streams. Call it more often than the shortest test period.
     * @return kRedundancyLost if a stream has no redundancy, or the error of the switch.
     */
    TSN_NODISCARD Status Tick(u64 nowNs) noexcept;

    TSN_NODISCARD Status GetCounters(u16 handle, FrerCounters& counters) const noexcept;

    /// Result of the last completed test period and of the path supervision.
    bool IsRedundant(u16 handle, u64 nowNs) const noexcept;

    /// One bit per silent path, for streams with recovery in software.
    u8          SilentPaths(u16 handle, u64 nowNs) const noexcept;
    std::size_t StreamCount() const noexcept { return count_; }

    /// Handle of a registered stream, for index < StreamCount().
    u16 HandleAt(std::size_t index) const noexcept;

private:
    struct Stream
    {
        FrerStreamEntry                entry;
        SequenceRecovery               recovery;
        std::array<u64, kMaxFrerPaths> seenAtNs;
        u64                            testStartedNs;
        u64                            passedBefore;
        u64                            discardedBefore;
        bool                           copiesMissing;
    };

    const Stream* Find(u16 handle) const noexcept;
    Stream*       Find(u16 handle) noexcept;
    u8            SilentPathsOf(const Stream& stream, u64 nowNs) const noexcept;

    /// Compare the counters of a test period with the number of paths.
    TSN_NODISCARD Status TestCopies(Stream& stream, u64 nowNs) noexcept;

    SwitchHal&                          hal_;
    std::array<Stream, kMaxFrerStreams> streams_ {};
    std::size_t                         count_ { 0U };
};

} // namespace tsn
} // namespace norxs

#endif // NORXS_TSN_FRER_MANAGER_HPP
