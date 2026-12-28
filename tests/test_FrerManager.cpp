// SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
// SPDX-FileCopyrightText: (c) 2026 norxs Technology LLC <contact@norxs.com>
/**
 * =====================================================================================
 * @file        test_FrerManager.cpp
 * @brief       Tests of the sequence recovery and of the path supervision.
 * @project     Deterministic TSN Zonal Backbone
 * @standards   GoogleTest, IEEE 802.1CB
 * @author      norxs-lab
 * @copyright   (c) 2026 norxs Technology LLC. All rights reserved.
 * =====================================================================================
 */

#include <random>
#include <set>

#include "test_support.hpp"

using namespace test;

namespace {

class Recovery : public ::testing::Test
{
protected:
    Recovery() { recovery.Reset(32U, static_cast<u32>(100U * kMs), 0U); }
    bool Accept(u32 number) { return recovery.Accept(static_cast<u16>(number), now); }

    SequenceRecovery recovery {};
    u64              now { 0U };
};

class Frer : public ::testing::Test
{
protected:
    /// Send frames on all paths of the mask, one per millisecond.
    void Send(u32 frames, u8 paths, u16 handle = 10U)
    {
        for (u32 i = 0U; i < frames; ++i)
        {
            now += kMs;
            for (u8 path = 0U; path < 2U; ++path)
            {
                if ((paths & (1U << path)) != 0U)
                {
                    bool pass = false;
                    ASSERT_OK(frer.Accept(handle, number, path, now, pass));
                }
            }
            ++number;
        }
    }

    FakeSwitch  hal {};
    FrerManager frer { hal };
    u64         now { 0U };
    u16         number { 65500U };
};

} // namespace

// ─── Sequence numbers ────────────────────────────────────────────────────────

TEST_F(Recovery, PassesEveryNumberOnceAcrossTheWrapAround)
{
    for (u32 i = 0U; i < 200000U; ++i)
    {
        now += kMs;
        ASSERT_TRUE(Accept(i)) << i;
        ASSERT_FALSE(Accept(i)) << i;
    }
    EXPECT_EQ(recovery.Counters().passed, 200000U);
    EXPECT_EQ(recovery.Counters().discarded, 200000U);
    EXPECT_EQ(recovery.Counters().outOfOrder, 0U);
    EXPECT_EQ(recovery.Counters().rogue, 0U);
    EXPECT_EQ(recovery.Counters().lost, 0U);
}

TEST_F(Recovery, AcceptsLateFramesWithinTheHistory)
{
    ASSERT_TRUE(Accept(100U));
    ASSERT_TRUE(Accept(131U)); // 31 ahead, the largest step
    EXPECT_FALSE(Accept(100U)); // still known
    EXPECT_TRUE(Accept(101U));
    EXPECT_FALSE(Accept(101U));
    EXPECT_FALSE(Accept(99U)); // 32 behind
    EXPECT_FALSE(Accept(163U)); // 32 ahead
    EXPECT_EQ(recovery.Counters().rogue, 2U);
    EXPECT_EQ(recovery.Counters().outOfOrder, 2U);
    EXPECT_EQ(recovery.Counters().discarded, 2U);
    EXPECT_EQ(recovery.Counters().passed, 3U);
}

TEST_F(Recovery, ARogueNumberDoesNotMoveTheWindow)
{
    ASSERT_TRUE(Accept(10U));
    EXPECT_FALSE(Accept(30000U));
    EXPECT_FALSE(Accept(50000U));
    EXPECT_FALSE(Accept(10U + 0x8000U));
    EXPECT_TRUE(Accept(11U));
    EXPECT_EQ(recovery.Counters().rogue, 3U);
}

TEST_F(Recovery, ARestartedSenderIsAcceptedAfterTheTimeout)
{
    ASSERT_TRUE(Accept(40000U));
    now += (100U * kMs) - 1U;
    EXPECT_FALSE(Accept(0U));
    now += 1U;
    EXPECT_TRUE(Accept(1U));
    EXPECT_FALSE(Accept(1U));
    EXPECT_TRUE(Accept(2U));
}

TEST_F(Recovery, CountsNumbersOfWhichNoCopyArrived)
{
    for (u32 i = 0U; i < 200U; ++i)
    {
        if ((i % 50U) != 49U)
        {
            ASSERT_TRUE(Accept(i));
        }
    }
    // 49, 99 and 149 have left the history, 199 was never announced.
    EXPECT_EQ(recovery.Counters().lost, 3U);

    // After a restart of the sender, the numbers before its first frame are not lost.
    now += 100U * kMs;
    for (u32 i = 0U; i < 40U; ++i)
    {
        ASSERT_TRUE(Accept(5000U + i));
    }
    EXPECT_EQ(recovery.Counters().lost, 3U);
}

TEST_F(Recovery, WorksWithTheShortestAndTheLongestHistory)
{
    for (const u8 length : { u8 { 2U }, u8 { 64U } })
    {
        recovery.Reset(length, static_cast<u32>(100U * kMs), now);
        ASSERT_TRUE(Accept(1000U));
        ASSERT_TRUE(Accept(1000U + length - 1U));
        EXPECT_FALSE(Accept(1000U));
        EXPECT_FALSE(Accept(999U));
        EXPECT_EQ(recovery.Counters().rogue, 1U);
        EXPECT_FALSE(Accept(1000U + (2U * length) - 1U));
        EXPECT_EQ(recovery.Counters().rogue, 2U);
    }
}

/// Two paths with different delays and losses: each number that arrives passes exactly once.
TEST_F(Recovery, NoNumberPassesTwiceOnUnequalPaths)
{
    std::mt19937  random(802U);
    std::set<u32> passed;
    std::set<u32> arrived;
    for (u32 i = 0U; i < 50000U; ++i)
    {
        now += kMs;
        for (const u32 delay : { 0U, 9U })
        {
            if ((i >= delay) && ((random() % 10U) != 0U))
            {
                const u32 number = i - delay;
                arrived.insert(number);
                if (Accept(number))
                {
                    ASSERT_TRUE(passed.insert(number).second) << number;
                }
            }
        }
    }
    EXPECT_EQ(passed, arrived);
}

// ─── Table ───────────────────────────────────────────────────────────────────

TEST_F(Frer, ChecksEveryEntry)
{
    const auto check = [](void (*change)(FrerStreamEntry&))
    {
        FrerStreamEntry entry = SampleStream();
        change(entry);
        return FrerManager::Check(entry).Error();
    };
    const ErrorCode invalid = ErrorCode::kInvalidArgument;
    EXPECT_EQ(check([](FrerStreamEntry&) {}), ErrorCode::kOk);
    EXPECT_EQ(check([](FrerStreamEntry& e) { e.paths = 1U; }), invalid);
    EXPECT_EQ(check([](FrerStreamEntry& e) { e.paths = 9U; }), invalid);
    EXPECT_EQ(check([](FrerStreamEntry& e) { e.paths = 8U; }), ErrorCode::kOk);
    EXPECT_EQ(check([](FrerStreamEntry& e) { e.historyLength = 1U; }), invalid);
    EXPECT_EQ(check([](FrerStreamEntry& e) { e.historyLength = 65U; }), invalid);
    EXPECT_EQ(check([](FrerStreamEntry& e) { e.historyLength = 64U; }), ErrorCode::kOk);
    EXPECT_EQ(check([](FrerStreamEntry& e) { e.vlanId = 4095U; }), invalid);
    EXPECT_EQ(check([](FrerStreamEntry& e) { e.resetTimeoutNs = 0U; }), invalid);
    EXPECT_EQ(check([](FrerStreamEntry& e) { e.pathTimeoutNs = 0U; }), invalid);
    EXPECT_EQ(check([](FrerStreamEntry& e) { e.testPeriodNs = 0U; }), invalid);
}

TEST_F(Frer, KeepsTheTableConsistent)
{
    for (u16 i = 0U; i < kMaxFrerStreams; ++i)
    {
        ASSERT_OK(frer.Register(SampleStream(i), 0U));
    }
    EXPECT_ERR(frer.Register(SampleStream(5U), 0U), kInvalidArgument);
    EXPECT_ERR(frer.Register(SampleStream(1000U), 0U), kTableFull);
    EXPECT_OK(frer.Deregister(0U));
    EXPECT_ERR(frer.Deregister(0U), kStreamUnknown);
    EXPECT_EQ(frer.StreamCount(), kMaxFrerStreams - 1U);
    EXPECT_EQ(hal.frer.size(), kMaxFrerStreams - 1U);
    EXPECT_EQ(frer.HandleAt(0U), kMaxFrerStreams - 1U);
    EXPECT_EQ(frer.HandleAt(kMaxFrerStreams - 1U), 0U);
    bool pass = false;
    EXPECT_OK(frer.Accept(kMaxFrerStreams - 1U, 1U, 0U, 0U, pass));
    EXPECT_TRUE(pass);
    frer.Reset();
    EXPECT_EQ(frer.StreamCount(), 0U);
}

TEST_F(Frer, AnErrorOfTheSwitchLeavesTheTableUnchanged)
{
    FrerStreamEntry wrong = SampleStream();
    wrong.paths           = 0U;
    EXPECT_ERR(frer.Register(wrong, 0U), kInvalidArgument);
    hal.failRegister = true;
    EXPECT_ERR(frer.Register(SampleStream(), 0U), kHalFailed);
    EXPECT_EQ(frer.StreamCount(), 0U);
    hal.failRegister = false;
    ASSERT_OK(frer.Register(SampleStream(), 0U));
    hal.failDeregister = true;
    EXPECT_ERR(frer.Deregister(10U), kHalFailed);
    EXPECT_EQ(frer.StreamCount(), 1U);
}

TEST_F(Frer, RefusesFramesWithWrongArguments)
{
    bool pass = true;
    EXPECT_ERR(frer.Accept(10U, 1U, 0U, 0U, pass), kStreamUnknown);
    EXPECT_FALSE(pass);
    ASSERT_OK(frer.Register(SampleStream(), 0U));
    pass = true;
    EXPECT_ERR(frer.Accept(10U, 1U, 2U, 0U, pass), kInvalidArgument);
    EXPECT_FALSE(pass);
    EXPECT_ERR(frer.Accept(10U, 1U, 255U, 0U, pass), kInvalidArgument);

    FrerStreamEntry inSwitch  = SampleStream(11U);
    inSwitch.recoveryInSwitch = true;
    ASSERT_OK(frer.Register(inSwitch, 0U));
    EXPECT_ERR(frer.Accept(11U, 1U, 0U, 0U, pass), kInvalidArgument);
}

// ─── Supervision ─────────────────────────────────────────────────────────────

TEST_F(Frer, ReportsASilentPathAndItsReturn)
{
    ASSERT_OK(frer.Register(SampleStream(), 0U));
    Send(100U, 3U);
    EXPECT_OK(frer.Tick(now));
    EXPECT_TRUE(frer.IsRedundant(10U, now));

    Send(20U, 1U);
    EXPECT_OK(frer.Tick(now));
    Send(1U, 1U);
    EXPECT_ERR(frer.Tick(now), kRedundancyLost);
    EXPECT_EQ(frer.SilentPaths(10U, now), 2U);
    EXPECT_FALSE(frer.IsRedundant(10U, now));

    Send(120U, 3U);
    EXPECT_ERR(frer.Tick(now), kRedundancyLost); // The period with the loss ends.
    Send(60U, 3U);
    EXPECT_OK(frer.Tick(now));
    EXPECT_TRUE(frer.IsRedundant(10U, now));
}

TEST_F(Frer, NoticesALossThatIsTooSmallForThePathTimeout)
{
    ASSERT_OK(frer.Register(SampleStream(), 0U));
    // Path 1 loses every tenth copy: 5 of 50 per period, more than the 2 that are tolerated.
    for (u32 i = 0U; i < 5U; ++i)
    {
        Send(9U, 3U);
        Send(1U, 1U);
    }
    EXPECT_ERR(frer.Tick(now), kRedundancyLost);
    EXPECT_EQ(frer.SilentPaths(10U, now), 0U);

    // Two missing copies per period are tolerated.
    Send(48U, 3U);
    Send(2U, 1U);
    EXPECT_OK(frer.Tick(now));
}

TEST_F(Frer, NoticesTooManyCopies)
{
    ASSERT_OK(frer.Register(SampleStream(), 0U));
    Send(50U, 3U);
    bool pass = false;
    for (u32 i = 0U; i < 3U; ++i)
    {
        ASSERT_OK(frer.Accept(10U, static_cast<u16>(number - 1U), 0U, now, pass));
        EXPECT_FALSE(pass);
    }
    EXPECT_ERR(frer.Tick(now), kRedundancyLost);
}

TEST_F(Frer, NoticesASilentStream)
{
    ASSERT_OK(frer.Register(SampleStream(), 0U));
    // 39 frames where at least 40 are expected.
    Send(39U, 3U);
    now = 50U * kMs;
    EXPECT_ERR(frer.Tick(now), kRedundancyLost);
    Send(50U, 3U);
    EXPECT_OK(frer.Tick(now));
}

TEST_F(Frer, SilenceOfASporadicStreamIsNoFault)
{
    FrerStreamEntry sporadic  = SampleStream();
    sporadic.minFramesPerTest = 0U;
    ASSERT_OK(frer.Register(sporadic, 0U));
    now = 1000U * kMs;
    EXPECT_OK(frer.Tick(now));
    EXPECT_EQ(frer.SilentPaths(10U, now), 0U);
    // Missing copies are one, as soon as they are more than the tolerance.
    Send(2U, 2U);
    now += 50U * kMs;
    EXPECT_OK(frer.Tick(now));
    Send(3U, 2U);
    now += 50U * kMs;
    EXPECT_ERR(frer.Tick(now), kRedundancyLost);
}

TEST_F(Frer, APathWithNumbersOutsideTheWindowCountsAsSilent)
{
    ASSERT_OK(frer.Register(SampleStream(), 0U));
    Send(1U, 3U);
    for (u32 i = 0U; i < 30U; ++i)
    {
        Send(1U, 1U);
        bool pass = false;
        ASSERT_OK(frer.Accept(10U, static_cast<u16>(number + 5000U), 1U, now, pass));
        EXPECT_FALSE(pass);
    }
    EXPECT_EQ(frer.SilentPaths(10U, now), 2U);
}

TEST_F(Frer, UsesTheCountersOfTheSwitch)
{
    FrerStreamEntry entry  = SampleStream();
    entry.recoveryInSwitch = true;
    entry.paths            = 3U;
    ASSERT_OK(frer.Register(entry, 0U));
    hal.frer[10U] = FrerCounters { 50U, 100U, 0U, 0U, 0U };
    EXPECT_OK(frer.Tick(50U * kMs));
    hal.frer[10U] = FrerCounters { 100U, 197U, 0U, 0U, 0U };
    EXPECT_ERR(frer.Tick(100U * kMs), kRedundancyLost);
    // The same loss inside the period is not evaluated before its end.
    hal.frer[10U] = FrerCounters { 150U, 297U, 0U, 0U, 0U };
    EXPECT_ERR(frer.Tick(149U * kMs), kRedundancyLost);
    EXPECT_OK(frer.Tick(150U * kMs));

    FrerCounters read {};
    ASSERT_OK(frer.GetCounters(10U, read));
    EXPECT_EQ(read.discarded, 297U);

    // After a reset of the counters, a new period starts without a finding.
    hal.frer[10U] = FrerCounters { 3U, 6U, 0U, 0U, 0U };
    EXPECT_OK(frer.Tick(200U * kMs));

    // The same if only the discarded frames count from 0 again.
    hal.frer[10U] = FrerCounters { 53U, 5U, 0U, 0U, 0U };
    EXPECT_OK(frer.Tick(250U * kMs));
    hal.frer[10U] = FrerCounters { 103U, 105U, 0U, 0U, 0U };
    EXPECT_OK(frer.Tick(300U * kMs));
    hal.frer[10U] = FrerCounters { 153U, 202U, 0U, 0U, 0U };
    EXPECT_ERR(frer.Tick(350U * kMs), kRedundancyLost);

    hal.failFrerCounters = true;
    EXPECT_ERR(frer.Tick(400U * kMs), kHalFailed);
    EXPECT_ERR(frer.GetCounters(10U, read), kHalFailed);
}

TEST_F(Frer, OneBrokenStreamIsEnoughForTheReport)
{
    ASSERT_OK(frer.Register(SampleStream(10U), 0U));
    ASSERT_OK(frer.Register(SampleStream(11U), 0U));
    Send(50U, 3U, 11U);
    EXPECT_ERR(frer.Tick(now), kRedundancyLost);
    EXPECT_FALSE(frer.IsRedundant(10U, now));
    EXPECT_TRUE(frer.IsRedundant(11U, now));
    frer.RestartSupervision(now);
    EXPECT_OK(frer.Tick(now));
    EXPECT_TRUE(frer.IsRedundant(10U, now));
}

TEST_F(Frer, AnswersForUnknownStreams)
{
    FrerCounters counters {};
    EXPECT_ERR(frer.GetCounters(1U, counters), kStreamUnknown);
    EXPECT_FALSE(frer.IsRedundant(1U, 0U));
    EXPECT_EQ(frer.SilentPaths(1U, 0U), 0U);
    ASSERT_OK(frer.Register(SampleStream(), 0U));
    Send(3U, 3U);
    ASSERT_OK(frer.GetCounters(10U, counters));
    EXPECT_EQ(counters.passed, 3U);
    EXPECT_EQ(counters.discarded, 3U);
}
