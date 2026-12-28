// SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
// SPDX-FileCopyrightText: (c) 2026 norxs Technology LLC <contact@norxs.com>
/**
 * =====================================================================================
 * @file        test_GateControlManager.cpp
 * @brief       Tests of the schedule checks. The delay bounds are compared with a simulation of
 *              the transmission rules of IEEE 802.1Q under the worst permitted traffic.
 * @project     Deterministic TSN Zonal Backbone
 * @standards   GoogleTest, IEEE 802.1Q (scheduled traffic)
 * @author      norxs-lab
 * @copyright   (c) 2026 norxs Technology LLC. All rights reserved.
 * =====================================================================================
 */

#include <algorithm>
#include <deque>
#include <random>

#include "test_support.hpp"

using namespace test;

namespace {

// ─── Simulation of a port ────────────────────────────────────────────────────

/// A sender that uses its envelope fully: the whole burst at once, then as fast as allowed.
class Sender
{
public:
    Sender(const TrafficEnvelope& traffic, u64 startNs, std::mt19937& random)
        : traffic_(traffic), atNs_(startNs), random_(random), tokens_(Scaled(traffic.burstBytes))
    {
        Choose();
    }

    /// Time of the next frame.
    u64 NextNs() const { return atNs_; }

    u32 Take()
    {
        const u32 size = size_;
        tokens_ -= Scaled(size);
        Choose();
        return size;
    }

private:
    /// Tokens in units of 1e-6 bit.
    static u64 Scaled(u32 bytes) { return static_cast<u64>(bytes) * 8000000ULL; }

    void Choose()
    {
        // Mostly the longest frames, sometimes a short one.
        size_ = ((random_() % 4U) != 0U) ? traffic_.maxFrameBytes
                                         : (1U + (random_() % traffic_.maxFrameBytes));
        const u64 needed = Scaled(size_);
        if (tokens_ < needed)
        {
            if (traffic_.rateKbps == 0U)
            {
                atNs_ = ~0ULL;
                return;
            }
            const u64 wait = ((needed - tokens_) + traffic_.rateKbps - 1U) / traffic_.rateKbps;
            atNs_ += wait;
            tokens_ += wait * traffic_.rateKbps;
        }
    }

    TrafficEnvelope traffic_;
    u64             atNs_;
    std::mt19937&   random_;
    u64             tokens_;
    u32             size_ { 0U };
};

class PortSimulation
{
public:
    explicit PortSimulation(const PortConfig& config) : PortSimulation(config, config, 0U) {}

    /// The second schedule replaces the first one at a time. The traffic stays the same.
    PortSimulation(const PortConfig& config, const PortConfig& next, u64 changeNs)
        : config_(config), next_(next), changeNs_(changeNs)
    {
    }

    /// Largest delay of each class during a number of cycles after the change. A frame that
    /// arrived before the change counts from there. A class without an envelope always has
    /// frames of the maximum length waiting.
    std::array<u64, kTrafficClasses> Run(u32 cycles, std::mt19937& random)
    {
        const u64 cycle = next_.schedule.cycleTimeNs;
        std::array<u64, kTrafficClasses>              worst {};
        std::array<std::deque<Frame>, kTrafficClasses> queues;
        std::vector<Sender>                           senders;
        std::vector<u8>                               classes;
        for (u8 i = 0U; i < kTrafficClasses; ++i)
        {
            if (config_.traffic[i].burstBytes != 0U)
            {
                const u64 startNs = random() % (changeNs_ + (2U * cycle));
                senders.emplace_back(config_.traffic[i], startNs, random);
                classes.push_back(i);
            }
        }
        u64 now = 0U;
        while (now < (changeNs_ + (cycles * cycle)))
        {
            u64 nextArrival = ~0ULL;
            for (std::size_t s = 0U; s < senders.size(); ++s)
            {
                while (senders[s].NextNs() <= now)
                {
                    const u64 at = senders[s].NextNs();
                    queues[classes[s]].push_back(Frame { at, senders[s].Take() });
                }
                nextArrival = std::min(nextArrival, senders[s].NextNs());
            }
            bool sent = false;
            for (int i = 7; (i >= 0) && (!sent); --i)
            {
                const u8   c         = static_cast<u8>(i);
                const bool saturated = config_.traffic[c].burstBytes == 0U;
                if (saturated || (!queues[c].empty()))
                {
                    const u32 bytes = saturated ? LongestFrame(c) : queues[c].front().bytes;
                    const u64 time  = (static_cast<u64>(bytes) * 8000U) / config_.linkMbps;
                    if (OpenFor(c, now, time))
                    {
                        now += time;
                        sent = true;
                        if (!saturated)
                        {
                            const u64 fromNs = std::max(queues[c].front().arrivedNs, changeNs_);
                            worst[c]         = std::max(worst[c], ElapsedNs(now, fromNs));
                            queues[c].pop_front();
                        }
                    }
                }
            }
            if (!sent)
            {
                now = std::min(nextArrival, NextGateChange(now));
            }
        }
        return worst;
    }

private:
    struct Frame
    {
        u64 arrivedNs;
        u32 bytes;
    };

    u32 LongestFrame(u8 c) const
    {
        return (config_.traffic[c].maxFrameBytes != 0U) ? config_.traffic[c].maxFrameBytes
                                                        : kMaxFrameBytes;
    }

    /// Gates of the entry that is in force at a time, and the time of its end.
    GateMask GatesAt(u64 now, u64& endNs) const
    {
        const bool            old      = now < changeNs_;
        const ScheduleParams& schedule = old ? config_.schedule : next_.schedule;
        u64         position = now - ((old ? now : (now - changeNs_)) % schedule.cycleTimeNs);
        std::size_t i        = 0U;
        for (;; ++i)
        {
            position += schedule.gcl[i].intervalNs;
            if (now < position)
            {
                endNs = old ? std::min(position, changeNs_) : position;
                return schedule.gcl[i].gates;
            }
        }
    }

    u64 NextGateChange(u64 now) const
    {
        u64 end = 0U;
        (void)GatesAt(now, end);
        return end;
    }

    /// A frame may start if its gate stays open until its end.
    bool OpenFor(u8 c, u64 now, u64 duration) const
    {
        u64 at = now;
        while (at < (now + duration))
        {
            u64 end = 0U;
            if ((GatesAt(at, end) & (1U << c)) == 0U)
            {
                return false;
            }
            at = end;
        }
        return true;
    }

    const PortConfig& config_;
    const PortConfig& next_;
    u64               changeNs_;
};

/// A schedule with a window for the safety class and up to seven more entries.
PortConfig RandomPort(std::mt19937& random)
{
    PortConfig config {};
    config.linkMbps          = ((random() % 2U) != 0U) ? 1000U : 100U;
    const u32 unit           = 8000U / (config.linkMbps / 100U); // 100 bytes on the link
    const u32 entries        = 1U + (random() % 8U);
    config.schedule.entryCount = static_cast<u16>(entries);
    u64 cycle                = 0U;
    for (u32 i = 0U; i < entries; ++i)
    {
        const u8 gates = (i == 0U) ? kSafetyOnly : static_cast<u8>(random());
        config.schedule.gcl[i] = GclEntry { gates, unit * (2U + static_cast<u32>(random() % 60U)) };
        cycle += config.schedule.gcl[i].intervalNs;
    }
    if (cycle < kMinCycleTimeNs)
    {
        config.schedule.gcl[entries - 1U].intervalNs += static_cast<u32>(kMinCycleTimeNs - cycle);
        cycle = kMinCycleTimeNs;
    }
    config.schedule.cycleTimeNs = cycle;
    for (u8 i = 0U; i < kTrafficClasses; ++i)
    {
        if ((i == kSafetyClass) || ((random() % 3U) != 0U))
        {
            const u32 frame = 64U + (random() % 400U);
            const u32 burst = frame * (1U + (random() % 4U));
            const u32 share = random() % 12U; // percent of the link
            config.traffic[i] = TrafficEnvelope { frame, burst, share * config.linkMbps * 10U, 0U };
        }
    }
    config.traffic[kSafetyClass].deadlineNs = kNsPerSecond;
    return config;
}

/// Bounds after a change of the schedule, see docs/architecture.md, section 4. The frames that
/// wait at the change have arrived within the old bound. They add to the burst of their class.
DelayBounds BoundsAfterChange(const PortConfig& config, const PortConfig& next)
{
    DelayAnalysis analysis {};
    DelayBounds   bounds {};
    PortConfig    changed { next };
    analysis.Compute(config, bounds);
    for (std::size_t i = 0U; i < kTrafficClasses; ++i)
    {
        TrafficEnvelope& traffic = changed.traffic[i];
        if (bounds[i] != kNoBound)
        {
            // 1 kbit/s for 1 ns are 1e-6 bit.
            const u64 waiting = ((traffic.rateKbps * bounds[i]) + 7999999U) / 8000000U;
            traffic.burstBytes += static_cast<u32>(waiting);
        }
        else
        {
            traffic.burstBytes = 0U; // Nobody knows how much is waiting.
        }
    }
    analysis.Compute(changed, bounds);
    return bounds;
}

class GateControl : public ::testing::Test
{
protected:
    ErrorCode Check(const PortConfig& config) { return gates.Validate(config, bounds).Error(); }

    FakeSwitch         hal {};
    GateControlManager gates { hal };
    DelayBounds        bounds {};
    PortConfig         port { SamplePort() };
};

} // namespace

// ─── Structure ───────────────────────────────────────────────────────────────

TEST_F(GateControl, AcceptsTheSample)
{
    EXPECT_EQ(Check(port), ErrorCode::kOk);
    EXPECT_EQ(hal.calls, 0);
}

TEST_F(GateControl, RejectsMalformedLists)
{
    ScheduleParams schedule = port.schedule;
    schedule.entryCount     = 0U;
    EXPECT_ERR(GateControlManager::CheckStructure(schedule), kGclEmpty);
    schedule.entryCount = kMaxGclEntries + 1U;
    EXPECT_ERR(GateControlManager::CheckStructure(schedule), kGclTooManyEntries);

    schedule             = port.schedule;
    schedule.cycleTimeNs = kMinCycleTimeNs - 1U;
    EXPECT_ERR(GateControlManager::CheckStructure(schedule), kCycleTimeTooShort);
    schedule.cycleTimeNs = kMaxCycleTimeNs + 1U;
    EXPECT_ERR(GateControlManager::CheckStructure(schedule), kCycleTimeTooLong);
    schedule.cycleTimeNs = port.schedule.cycleTimeNs + 1U;
    EXPECT_ERR(GateControlManager::CheckStructure(schedule), kIntervalSumMismatch);

    schedule                    = port.schedule;
    schedule.gcl[1U].intervalNs = 0U;
    EXPECT_ERR(GateControlManager::CheckStructure(schedule), kZeroIntervalEntry);

    schedule                      = port.schedule;
    schedule.baseTime.nanoseconds = 1000000000U;
    EXPECT_ERR(GateControlManager::CheckStructure(schedule), kInvalidArgument);
    schedule.baseTime = PtpTimestamp { 1ULL << 48U, 0U };
    EXPECT_ERR(GateControlManager::CheckStructure(schedule), kInvalidArgument);
}

TEST_F(GateControl, AcceptsTheLimitsOfTheCycleAndTheLongestList)
{
    ScheduleParams schedule {};
    schedule.entryCount  = 1U;
    schedule.cycleTimeNs = kMinCycleTimeNs;
    schedule.gcl[0U]     = GclEntry { kSafetyOnly, static_cast<u32>(kMinCycleTimeNs) };
    EXPECT_OK(GateControlManager::CheckStructure(schedule));
    schedule.cycleTimeNs = kMaxCycleTimeNs;
    schedule.gcl[0U]     = GclEntry { kSafetyOnly, static_cast<u32>(kMaxCycleTimeNs) };
    EXPECT_OK(GateControlManager::CheckStructure(schedule));

    // 256 entries that open and close the class 7 give the largest number of windows.
    port.schedule.entryCount  = kMaxGclEntries;
    port.schedule.cycleTimeNs = kMaxGclEntries * 10000ULL;
    for (std::size_t i = 0U; i < kMaxGclEntries; ++i)
    {
        port.schedule.gcl[i] = GclEntry { ((i % 2U) == 0U) ? kSafetyOnly : GateMask { 0x20U }, 10000U };
    }
    port.traffic[5U] = TrafficEnvelope {};
    EXPECT_EQ(Check(port), ErrorCode::kOk);
    // From the end of a window: one frame that does not fit, the gap, the burst.
    EXPECT_EQ(bounds[7U], 1024U + 10000U + 2048U);
}

TEST_F(GateControl, RejectsContradictoryTraffic)
{
    const auto check = [this](void (*change)(PortConfig&))
    {
        PortConfig config = SamplePort();
        change(config);
        return Check(config);
    };
    const ErrorCode invalid = ErrorCode::kInvalidArgument;
    EXPECT_EQ(check([](PortConfig& c) { c.port = kMaxSwitchPorts; }), invalid);
    EXPECT_EQ(check([](PortConfig& c) { c.linkMbps = 9U; }), invalid);
    EXPECT_EQ(check([](PortConfig& c) { c.linkMbps = 100001U; }), invalid);
    EXPECT_EQ(check([](PortConfig& c) { c.traffic[5U].maxFrameBytes = 1543U; }), invalid);
    EXPECT_EQ(check([](PortConfig& c) { c.traffic[5U].maxFrameBytes = 0U; }), invalid);
    EXPECT_EQ(check([](PortConfig& c) { c.traffic[5U].burstBytes = 1541U; }), invalid);
    EXPECT_EQ(check([](PortConfig& c) { c.traffic[5U].burstBytes = 125000001U; }), invalid);
    EXPECT_EQ(check([](PortConfig& c) { c.traffic[5U].rateKbps = 1000001U; }), invalid);
    EXPECT_EQ(check([](PortConfig& c) { c.traffic[4U].deadlineNs = 1U; }), invalid);
    EXPECT_EQ(check([](PortConfig& c) { c.traffic[7U].deadlineNs = 0U; }), invalid);
    EXPECT_EQ(check([](PortConfig& c) { c.schedule.entryCount = 0U; }), ErrorCode::kGclEmpty);
}

TEST_F(GateControl, RequiresAWindowForTheSafetyClassAlone)
{
    port.schedule.gcl[0U].gates = 0x81U;
    EXPECT_EQ(Check(port), ErrorCode::kSafetyWindowAbsent);

    port                             = SamplePort();
    port.schedule.gcl[0U].intervalNs = 1023U; // The longest frame needs 1024 ns.
    port.schedule.gcl[2U].intervalNs += 30000U - 1023U;
    EXPECT_EQ(Check(port), ErrorCode::kSafetyWindowTooShort);
}

// ─── Delay bounds ────────────────────────────────────────────────────────────

TEST_F(GateControl, BoundOfTheSafetyClassIsTheGapPlusItsTraffic)
{
    // Worst case: the last frame does not fit into the end of the window. 1024 ns for it,
    // 970 us until the next window, 2048 ns for the burst.
    ASSERT_EQ(Check(port), ErrorCode::kOk);
    EXPECT_EQ(bounds[7U], 1024U + 970000U + 2048U);

    port.traffic[7U].deadlineNs = bounds[7U];
    EXPECT_EQ(Check(port), ErrorCode::kOk);
    port.traffic[7U].deadlineNs = bounds[7U] - 1U;
    EXPECT_EQ(Check(port), ErrorCode::kDeadlineViolation);
}

TEST_F(GateControl, BoundIncludesABlockingFrameOfALowerClass)
{
    ASSERT_EQ(Check(port), ErrorCode::kOk);
    const u64 alone = bounds[5U];
    // The class 4 shares the window. Its frames are unknown and count with 1542 bytes. The
    // frame can delay the class 5 at the end of a window and at the start of the next one.
    EXPECT_EQ(alone, (12336U + 12336U) + 900000U + 12336U + 24672U);

    port.schedule.gcl[1U].gates = 0x20U;
    ASSERT_EQ(Check(port), ErrorCode::kOk);
    EXPECT_EQ(bounds[5U], alone - (2U * 12336U));
}

TEST_F(GateControl, BoundIncludesTheTrafficOfHigherClasses)
{
    // The classes 5 and 6 share the window of 100 us.
    port.schedule.gcl[1U].gates = 0x60U;
    port.traffic[6U]            = TrafficEnvelope { 200U, 200U, 1000U, 0U };
    ASSERT_EQ(Check(port), ErrorCode::kOk);
    // Class 6: a frame of the class 5 at the end and at the start of a window.
    EXPECT_EQ(bounds[6U], (12336U + 1600U) + 900000U + 12336U + 1600U);
    // Class 5: the burst of the class 6, its rate during its own delay of 927,872 ns and
    // during the two windows with the gap between them.
    EXPECT_EQ(bounds[5U], 12336U + 900000U + (24672U + 1600U + 928U + 1100U));
}

TEST_F(GateControl, BoundOfTrafficForSeveralWindowsFollowsTheRate)
{
    // The class 5 has two windows per cycle and shares the second one with the class 6.
    port.schedule.entryCount = 5U;
    port.schedule.gcl[1U]    = GclEntry { 0x20U, 100000U };
    port.schedule.gcl[2U]    = GclEntry { 0x0FU, 400000U };
    port.schedule.gcl[3U]    = GclEntry { 0x60U, 50000U };
    port.schedule.gcl[4U]    = GclEntry { 0x0FU, 420000U };
    port.traffic[5U]         = TrafficEnvelope { 1542U, 14U * 1542U, 20000U, 0U };
    port.traffic[6U]         = TrafficEnvelope { 200U, 200U, 1000U, 0U };
    ASSERT_EQ(Check(port), ErrorCode::kOk);
    // Without the frame that does not fit, 87,664 ns and 37,664 ns are usable per cycle: a
    // rate of 125,328 ppm. The largest lag is seen from the end of the first window:
    // 912,336 ns - 37,664 ns / 0.125328 = 611,813 ns. The class 6 takes 2,578 ns and 1,000 ppm:
    // ((172,704 + 2,578) ns + 0.125328 * 611,813 ns) / 0.124328, rounded up.
    EXPECT_EQ(bounds[5U], 2026570U);
}

TEST_F(GateControl, AnOpenGateNeedsNoWaiting)
{
    // The class 7 is always open. One frame of a lower class can be on the link.
    port.schedule.gcl[1U].gates = 0xB0U;
    port.schedule.gcl[2U].gates = 0x8FU;
    ASSERT_EQ(Check(port), ErrorCode::kOk);
    EXPECT_EQ(bounds[7U], 12336U + 2048U);
}

TEST_F(GateControl, NeighbouringEntriesFormOneWindow)
{
    ASSERT_EQ(Check(port), ErrorCode::kOk);
    const DelayBounds expected = bounds;
    port.schedule.entryCount   = 4U;
    port.schedule.gcl[1U]      = GclEntry { 0x30U, 20000U };
    port.schedule.gcl[2U]      = GclEntry { 0x30U, 80000U };
    port.schedule.gcl[3U]      = GclEntry { 0x0FU, 870000U };
    ASSERT_EQ(Check(port), ErrorCode::kOk);
    EXPECT_EQ(bounds, expected);
}

TEST_F(GateControl, ADelayAboveASecondCountsAsNoBound)
{
    port.schedule.cycleTimeNs        = kMaxCycleTimeNs;
    port.schedule.gcl[2U].intervalNs = 999870000U;
    port.traffic[5U]                 = TrafficEnvelope {};
    port.traffic[7U]                 = TrafficEnvelope { 128U, 256U, 0U, ~0ULL };
    ASSERT_EQ(Check(port), ErrorCode::kOk);
    EXPECT_EQ(bounds[7U], 1024U + 999970000U + 2048U);
    port.traffic[7U].burstBytes = 5000U; // More than one window: two cycles.
    ASSERT_EQ(Check(port), ErrorCode::kOk);
    EXPECT_EQ(bounds[7U], kNoBound);
}

TEST_F(GateControl, UnknownTrafficGivesNoBound)
{
    // The classes 0 to 4 have no declared traffic.
    ASSERT_EQ(Check(port), ErrorCode::kOk);
    EXPECT_EQ(bounds[4U], kNoBound);
    EXPECT_EQ(bounds[0U], kNoBound);

    // A higher class with unknown traffic takes the bound from all lower ones.
    port.schedule.gcl[1U].gates = 0x60U;
    EXPECT_EQ(Check(port), ErrorCode::kDeadlineViolation);
    EXPECT_EQ(bounds[5U], kNoBound);
    port.traffic[6U] = TrafficEnvelope { 200U, 200U, 1000U, 0U };
    EXPECT_EQ(Check(port), ErrorCode::kOk);
}

TEST_F(GateControl, OverloadGivesNoBound)
{
    // 100 us of 1 ms are open. More than a tenth of the link cannot pass.
    port.traffic[5U].rateKbps = 110000U;
    EXPECT_EQ(Check(port), ErrorCode::kDeadlineViolation);
    EXPECT_EQ(bounds[5U], kNoBound);
    // The overload takes the bound from the class 4 in the same window.
    port.traffic[4U] = TrafficEnvelope { 200U, 200U, 1000U, 0U };
    EXPECT_EQ(Check(port), ErrorCode::kDeadlineViolation);
    EXPECT_EQ(bounds[4U], kNoBound);

    // A window that never holds a frame behind a blocking one.
    port                             = SamplePort();
    port.schedule.gcl[1U].intervalNs = 24000U;
    port.schedule.gcl[2U].intervalNs = 946000U;
    EXPECT_EQ(Check(port), ErrorCode::kDeadlineViolation);
    EXPECT_EQ(bounds[5U], kNoBound);

    // A closed gate.
    port                        = SamplePort();
    port.schedule.gcl[1U].gates = 0x10U;
    EXPECT_EQ(Check(port), ErrorCode::kDeadlineViolation);
    EXPECT_EQ(bounds[5U], kNoBound);
}

TEST_F(GateControl, TrafficForSeveralWindowsHasABound)
{
    // 14 frames need more than one window of 100 us.
    port.traffic[5U] = TrafficEnvelope { 1542U, 14U * 1542U, 20000U, 0U };
    ASSERT_EQ(Check(port), ErrorCode::kOk);
    EXPECT_NE(bounds[5U], kNoBound);
    EXPECT_GT(bounds[5U], 2000000U);
    EXPECT_LT(bounds[5U], 4500000U);
}

TEST_F(GateControl, AWindowAcrossTheEndOfTheCycleIsOneWindow)
{
    // The same schedule, started shortly before the end of the window of the safety class.
    // Neither the rest of 1 us nor the burst would fit into it.
    ASSERT_EQ(Check(port), ErrorCode::kOk);
    const DelayBounds expected = bounds;
    port.schedule.entryCount   = 4U;
    port.schedule.gcl[0U].intervalNs = 1000U;
    port.schedule.gcl[3U]            = GclEntry { kSafetyOnly, 29000U };
    ASSERT_EQ(Check(port), ErrorCode::kOk);
    EXPECT_EQ(bounds, expected);
}

TEST(DelayBoundsProperty, NoSimulatedFrameIsLaterThanItsBound)
{
    std::mt19937       random(20261222U);
    FakeSwitch         hal {};
    GateControlManager gates { hal };
    u32                compared   = 0U;
    double             closest    = 0.0;
    double             sumOfRatio = 0.0;
    ResultFile         results("delay_bounds.csv", "class,simulated_ns,bound_ns");
    for (u32 round = 0U; round < 3000U; ++round)
    {
        const PortConfig config = RandomPort(random);
        DelayBounds      bounds {};
        const ErrorCode  result = gates.Validate(config, bounds).Error();
        ASSERT_TRUE((result == ErrorCode::kOk) || (result == ErrorCode::kDeadlineViolation)
                    || (result == ErrorCode::kSafetyWindowTooShort));
        if (result == ErrorCode::kSafetyWindowTooShort)
        {
            continue;
        }
        std::array<u64, kTrafficClasses> worst {};
        for (u32 phase = 0U; phase < 12U; ++phase)
        {
            const auto delays = PortSimulation(config).Run(24U, random);
            for (std::size_t i = 0U; i < kTrafficClasses; ++i)
            {
                worst[i] = std::max(worst[i], delays[i]);
            }
        }
        for (std::size_t i = 0U; i < kTrafficClasses; ++i)
        {
            if ((config.traffic[i].burstBytes != 0U) && (bounds[i] != kNoBound))
            {
                ASSERT_LE(worst[i], bounds[i]) << "round " << round << ", class " << i;
                const double ratio =
                    static_cast<double>(worst[i]) / static_cast<double>(bounds[i]);
                closest = std::max(closest, ratio);
                sumOfRatio += ratio;
                results.Add(i, worst[i], bounds[i]);
                ++compared;
            }
        }
    }
    RecordProperty("compared", static_cast<int>(compared));
    RecordProperty("closest_percent", static_cast<int>(closest * 100.0));
    std::printf("%u bounds compared, closest simulated delay %.1f %%, average %.1f %%\n", compared,
                closest * 100.0, 100.0 * sumOfRatio / compared);
    // A bound that is far too large would pass the comparison as well.
    EXPECT_GT(compared, 5000U);
    EXPECT_GT(closest, 0.98);
}

/// The schedule changes at any time of its cycle, to one with other windows.
TEST(DelayBoundsProperty, AfterAChangeNoSimulatedFrameIsLaterThanItsBound)
{
    std::mt19937  random(20261228U);
    DelayAnalysis analysis {};
    u32           compared = 0U;
    u32           needed   = 0U; // Delays above the bound that ignores the waiting frames
    double        closest  = 0.0;
    for (u32 round = 0U; round < 3000U; ++round)
    {
        const PortConfig config = RandomPort(random);
        PortConfig       next   = RandomPort(random);
        if (next.linkMbps != config.linkMbps)
        {
            continue;
        }
        next.traffic        = config.traffic;
        const u32  entries  = next.schedule.entryCount;
        const auto firstOne = next.schedule.gcl.begin();
        std::rotate(firstOne, firstOne + (random() % entries), firstOne + entries);

        DelayBounds alone {};
        analysis.Compute(next, alone);
        const DelayBounds                bounds = BoundsAfterChange(config, next);
        std::array<u64, kTrafficClasses> worst {};
        for (u32 phase = 0U; phase < 12U; ++phase)
        {
            const u64  cycle    = config.schedule.cycleTimeNs;
            const u64  changeNs = (12U * cycle) + (random() % cycle);
            const auto delays   = PortSimulation(config, next, changeNs).Run(24U, random);
            for (std::size_t i = 0U; i < kTrafficClasses; ++i)
            {
                worst[i] = std::max(worst[i], delays[i]);
            }
        }
        for (std::size_t i = 0U; i < kTrafficClasses; ++i)
        {
            if ((config.traffic[i].burstBytes != 0U) && (bounds[i] != kNoBound))
            {
                ASSERT_LE(worst[i], bounds[i]) << "round " << round << ", class " << i;
                needed += (worst[i] > alone[i]) ? 1U : 0U;
                closest = std::max(closest,
                                   static_cast<double>(worst[i]) / static_cast<double>(bounds[i]));
                ++compared;
            }
        }
    }
    std::printf("%u bounds compared, closest simulated delay %.1f %%, %u above the bound without "
                "the waiting frames\n",
                compared, closest * 100.0, needed);
    EXPECT_GT(compared, 2000U);
    EXPECT_GT(closest, 0.98);
    EXPECT_GT(needed, 10U);
}

// ─── Change of the schedule ──────────────────────────────────────────────────

TEST_F(GateControl, StartsInTheFutureWithThePhaseOfTheBaseTime)
{
    hal.clockNs                        = 5123456789ULL;
    port.schedule.baseTime             = PtpTimestamp { 1ULL, 250000U };
    ASSERT_OK(gates.Prepare(port));
    ASSERT_OK(gates.Activate(0U, 2U * kMs, 0U));
    const u64 start = ToNs(hal.ports[0U].next.baseTime);
    EXPECT_GE(start, hal.clockNs + (2U * kMs));
    EXPECT_LT(start, hal.clockNs + (3U * kMs));
    EXPECT_EQ(start % kMs, 250000U);
}

TEST_F(GateControl, ABaseTimeExactlyAtTheLeadIsUsed)
{
    hal.clockNs            = 1000000000ULL;
    port.schedule.baseTime = PtpTimestamp { 0ULL, 0U };
    ASSERT_OK(gates.Prepare(port));
    ASSERT_OK(gates.Activate(0U, kMs, 0U));
    EXPECT_EQ(ToNs(hal.ports[0U].next.baseTime), 1001000000ULL);
}

TEST_F(GateControl, KeepsABaseTimeAheadAndRefusesADistantOne)
{
    hal.clockNs            = 1000000000ULL;
    port.schedule.baseTime = PtpTimestamp { 1ULL, 500000000U };
    ASSERT_OK(gates.Prepare(port));
    ASSERT_OK(gates.Activate(0U, kMs, 0U));
    EXPECT_EQ(ToNs(hal.ports[0U].next.baseTime), 1500000000ULL);
    // The limit for the change includes the waiting time.
    EXPECT_ERR(gates.Poll(0U, 501U * kMs), kSwapPending);
    EXPECT_ERR(gates.Poll(0U, 503U * kMs), kHalTimeout);

    port.schedule.baseTime = PtpTimestamp { 1000ULL, 0U };
    ASSERT_OK(gates.Prepare(port));
    EXPECT_ERR(gates.Activate(0U, kMs, 0U), kInvalidArgument);
}

TEST_F(GateControl, TimesFurtherApartThanTheLimitAreRefused)
{
    // 317 years, the largest distance with which the start is calculated
    constexpr u64 kLimitNs = 10000000000ULL * kNsPerSecond;
    port.schedule.baseTime = PtpTimestamp { 0ULL, 0U };
    ASSERT_OK(gates.Prepare(port));
    hal.clockNs = kLimitNs - kMs;
    ASSERT_OK(gates.Activate(0U, kMs, 0U));
    EXPECT_EQ(ToNs(hal.ports[0U].next.baseTime), kLimitNs);

    ASSERT_OK(gates.Prepare(port));
    hal.clockNs = kLimitNs + kNsPerSecond;
    hal.calls   = 0;
    EXPECT_ERR(gates.Activate(0U, kMs, 0U), kInvalidArgument);
    EXPECT_EQ(hal.calls, 0);
}

TEST_F(GateControl, FollowsTheChangeAndComparesTheResult)
{
    EXPECT_ERR(gates.Activate(0U, kMs, 0U), kNotInitialised);
    ASSERT_OK(gates.Prepare(port));
    EXPECT_ERR(gates.Verify(0U), kNotPermitted);
    EXPECT_ERR(gates.Poll(0U, 0U), kNotPermitted);
    ASSERT_OK(gates.Activate(0U, kMs, 0U));
    EXPECT_TRUE(gates.IsPending(0U));
    EXPECT_ERR(gates.Poll(0U, 0U), kSwapPending);
    hal.Advance(kMs);
    EXPECT_OK(gates.Poll(0U, kMs));
    EXPECT_TRUE(gates.IsActive(0U));
    EXPECT_OK(gates.Verify(0U));

    // The switch may report a later start of a cycle as base time.
    hal.ports[0U].running.baseTime = PtpTimestamp { 7ULL, 3000000U };
    EXPECT_OK(gates.Verify(0U));
}

TEST_F(GateControl, ComparesThePhaseInBothDirections)
{
    hal.clockNs = 5U * kNsPerSecond;
    ASSERT_OK(gates.Prepare(port));
    ASSERT_OK(gates.Activate(0U, kMs, 0U));
    hal.Advance(kMs);
    ASSERT_OK(gates.Poll(0U, kMs));
    const auto verify = [this](u64 seconds, u32 nanoseconds)
    {
        hal.ports[0U].running.baseTime = PtpTimestamp { seconds, nanoseconds };
        return gates.Verify(0U).Error();
    };
    EXPECT_EQ(verify(4U, 0U), ErrorCode::kOk);
    EXPECT_EQ(verify(4U, 1U), ErrorCode::kScheduleMismatch);
    EXPECT_EQ(verify(6U, 0U), ErrorCode::kOk);
    EXPECT_EQ(verify(6U, 1U), ErrorCode::kScheduleMismatch);
    // Too far away for the comparison
    EXPECT_EQ(verify(10000000005U, 0U), ErrorCode::kOk);
    EXPECT_EQ(verify(10000000006U, 0U), ErrorCode::kScheduleMismatch);
}

TEST_F(GateControl, NoticesEveryDifferenceInTheSwitch)
{
    ASSERT_OK(gates.Prepare(port));
    ASSERT_OK(gates.Activate(0U, kMs, 0U));
    hal.Advance(kMs);
    ASSERT_OK(gates.Poll(0U, kMs));

    const ScheduleParams good = hal.ports[0U].running;
    const auto check = [this, &good](void (*change)(ScheduleParams&))
    {
        hal.ports[0U].running = good;
        change(hal.ports[0U].running);
        return gates.Verify(0U).Error();
    };
    const ErrorCode mismatch = ErrorCode::kScheduleMismatch;
    EXPECT_EQ(check([](ScheduleParams& s) { s.gcl[2U].gates ^= 1U; }), mismatch);
    EXPECT_EQ(check([](ScheduleParams& s) { ++s.gcl[0U].intervalNs; }), mismatch);
    EXPECT_EQ(check([](ScheduleParams& s) { ++s.cycleTimeNs; }), mismatch);
    EXPECT_EQ(check([](ScheduleParams& s) { ++s.entryCount; }), mismatch);
    EXPECT_EQ(check([](ScheduleParams& s) { ++s.baseTime.nanoseconds; }), mismatch);
    EXPECT_EQ(check([](ScheduleParams& s) { s.baseTime.nanoseconds = 1000000000U; }), mismatch);
    EXPECT_EQ(check([](ScheduleParams&) {}), ErrorCode::kOk);
    hal.emptyRead = true;
    EXPECT_ERR(gates.Verify(0U), kScheduleMismatch);
    hal.failRead = true;
    EXPECT_ERR(gates.Verify(0U), kHalFailed);
}

TEST_F(GateControl, AWrongScheduleAfterTheChangeStaysPending)
{
    ASSERT_OK(gates.Prepare(port));
    ASSERT_OK(gates.Activate(0U, kMs, 0U));
    hal.Advance(kMs);
    hal.ports[0U].running.gcl[0U].gates = 0U;
    EXPECT_ERR(gates.Poll(0U, kMs), kScheduleMismatch);
    EXPECT_FALSE(gates.IsActive(0U));
    hal.ports[0U].running.gcl[0U].gates = kSafetyOnly;
    EXPECT_OK(gates.Poll(0U, kMs));
}

TEST_F(GateControl, ReportsErrorsOfTheSwitch)
{
    ASSERT_OK(gates.Prepare(port));
    hal.failReadClock = true;
    EXPECT_ERR(gates.Activate(0U, kMs, 0U), kHalFailed);
    EXPECT_EQ(hal.calls, 0);
    hal.failReadClock = false;
    hal.wrongClock    = true;
    EXPECT_ERR(gates.Activate(0U, kMs, 0U), kHalFailed);
    EXPECT_EQ(hal.calls, 0);
    hal.wrongClock = false;
    hal.failApply  = true;
    EXPECT_ERR(gates.Activate(0U, kMs, 0U), kHalFailed);
    hal.failApply = false;
    ASSERT_OK(gates.Activate(0U, kMs, 0U));
    hal.failPending = true;
    EXPECT_ERR(gates.Poll(0U, 0U), kHalFailed);
}

TEST_F(GateControl, ARejectedUpdateLeavesTheRunningScheduleInForce)
{
    EXPECT_ERR(gates.Update(port, kMs, 0U), kNotPermitted);
    ASSERT_OK(gates.Prepare(port));
    ASSERT_OK(gates.Activate(0U, kMs, 0U));
    EXPECT_ERR(gates.Update(port, kMs, 0U), kNotPermitted);
    hal.Advance(kMs);
    ASSERT_OK(gates.Poll(0U, kMs));

    PortConfig wrong              = port;
    wrong.schedule.gcl[0U].gates  = 0xFFU;
    EXPECT_ERR(gates.Update(wrong, kMs, kMs), kSafetyWindowAbsent);
    hal.failReadClock = true;
    EXPECT_ERR(gates.Update(port, kMs, kMs), kHalFailed);
    hal.failReadClock = false;
    EXPECT_TRUE(gates.IsActive(0U));
    EXPECT_OK(gates.Verify(0U));

    PortConfig other                  = port;
    other.schedule.gcl[0U].intervalNs = 40000U;
    other.schedule.gcl[2U].intervalNs = 860000U;
    ASSERT_OK(gates.Update(other, kMs, kMs));
    EXPECT_EQ(ToNs(hal.ports[0U].next.baseTime), 2U * kMs);
    EXPECT_TRUE(gates.IsPending(0U));
    hal.Advance(2U * kMs);
    EXPECT_OK(gates.Poll(0U, 3U * kMs));
    EXPECT_EQ(hal.ports[0U].running.gcl[0U].intervalNs, 40000U);
    DelayBounds now {};
    ASSERT_OK(gates.GetBounds(0U, now));
    EXPECT_EQ(now[7U], 1024U + 960000U + 2048U);
}

TEST_F(GateControl, TheSafeSchedulePassesOnlyTheSafetyClass)
{
    ASSERT_OK(gates.Prepare(port));
    hal.clockNs = 5000000000ULL;
    ASSERT_OK(gates.ActivateSafeSchedule(0U, kMs, 0U));
    const ScheduleParams& next = hal.ports[0U].next;
    ASSERT_EQ(next.entryCount, 1U);
    EXPECT_EQ(next.gcl[0U].gates, kSafetyOnly);
    EXPECT_EQ(next.gcl[0U].intervalNs, next.cycleTimeNs);
    EXPECT_EQ(ToNs(next.baseTime), 5001000000ULL);
    hal.Advance(kMs);
    EXPECT_OK(gates.Poll(0U, kMs));

    // Without a clock, or with an impossible time, it starts at once.
    hal.failReadClock = true;
    ASSERT_OK(gates.ActivateSafeSchedule(0U, kMs, 0U));
    EXPECT_EQ(ToNs(hal.ports[0U].next.baseTime), 0U);
    hal.failReadClock = false;
    hal.wrongClock    = true;
    ASSERT_OK(gates.ActivateSafeSchedule(0U, 2U * kMs, 0U));
    EXPECT_EQ(ToNs(hal.ports[0U].next.baseTime), 0U);
    EXPECT_ERR(gates.ActivateSafeSchedule(kMaxSwitchPorts, kMs, 0U), kInvalidArgument);
}

TEST_F(GateControl, AnswersForUnknownPorts)
{
    DelayBounds unused {};
    EXPECT_FALSE(gates.IsPrepared(0U));
    EXPECT_FALSE(gates.IsPrepared(kMaxSwitchPorts));
    EXPECT_FALSE(gates.IsActive(kMaxSwitchPorts));
    EXPECT_FALSE(gates.IsPending(kMaxSwitchPorts));
    EXPECT_ERR(gates.GetBounds(kMaxSwitchPorts, unused), kNotInitialised);
    ASSERT_OK(gates.Prepare(port));
    EXPECT_TRUE(gates.IsPrepared(0U));
    gates.Reset();
    EXPECT_FALSE(gates.IsPrepared(0U));
    port.linkMbps = 0U;
    EXPECT_ERR(gates.Prepare(port), kInvalidArgument);
}
