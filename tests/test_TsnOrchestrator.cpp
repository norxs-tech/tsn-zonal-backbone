// SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
// SPDX-FileCopyrightText: (c) 2026 norxs Technology LLC <contact@norxs.com>
/**
 * =====================================================================================
 * @file        test_TsnOrchestrator.cpp
 * @brief       Tests of the start-up, the supervision, the recovery and the safe state.
 * @project     Deterministic TSN Zonal Backbone
 * @standards   GoogleTest, IEEE 802.1Q, IEEE 802.1AS, IEEE 802.1CB, IEEE 802.1AE
 * @author      norxs-lab
 * @copyright   (c) 2026 norxs Technology LLC. All rights reserved.
 * =====================================================================================
 */

#include <random>

#include "test_support.hpp"

using namespace test;

namespace {

constexpr u64 kEpoch = 1700000000ULL * kNsPerSecond;

/// Two ports, two redundant streams, one filter, grandmaster of its own.
OrchestratorConfig SampleBackbone()
{
    OrchestratorConfig config {};
    config.ptp.isGrandmaster          = true;
    config.portCount                  = 2U;
    config.ports[0U]                  = SamplePort(1U);
    config.ports[1U]                  = SamplePort(3U);
    config.streamCount                = 2U;
    config.streams[0U]                = SampleStream(10U);
    config.streams[1U]                = SampleStream(11U);
    config.streams[1U].minFramesPerTest = 0U;
    config.filterCount                = 1U;
    config.filters[0U]                = StreamFilter { 20U, {}, 100U, 128U, 2048U, 256U, false };
    config.startTimeoutNs             = 5U * kNsPerSecond;
    config.activationLeadNs           = 2U * kMs;
    config.checkPeriodNs              = 10U * kMs;
    config.maxTickGapNs               = 5U * kMs;
    config.recoveryTimeNs             = 500U * kMs;
    config.confirmCount               = 3U;
    config.maxAuthFailures            = 0U;
    config.maxFilterDrops             = 0U;
    return config;
}

class Backbone : public ::testing::Test
{
protected:
    /// One call per millisecond, with frames on both paths of the stream 10.
    ErrorCode Run(u64 milliseconds, u8 paths = 3U)
    {
        ErrorCode result = ErrorCode::kOk;
        for (u64 i = 0U; i < milliseconds; ++i)
        {
            now += kMs;
            hal.Advance(kMs);
            for (u8 path = 0U; path < 2U; ++path)
            {
                if (((paths & (1U << path)) != 0U) && (!config.streams[0U].recoveryInSwitch))
                {
                    bool pass = false;
                    EXPECT_OK(backbone.OnFrame(10U, sequence, path, now, pass));
                    passed += pass ? 1U : 0U;
                }
            }
            ++sequence;
            result = backbone.Tick(now).Error();
        }
        return result;
    }

    void Start()
    {
        hal.clockNs = kEpoch;
        ASSERT_OK(backbone.Init(config, now));
        ASSERT_OK(backbone.AddMacsecChannel(MacsecChannelConfig { 4U, {}, {}, 0U, true, true }));
        ASSERT_OK(backbone.Start(now));
        ASSERT_EQ(Run(10U), ErrorCode::kOk);
        ASSERT_EQ(backbone.State(), OrchestratorState::kRunning);
    }

    bool OnlySafetyPasses(u8 port)
    {
        const ScheduleParams& running = hal.ports[port].running;
        return (running.entryCount == 1U) && (running.gcl[0U].gates == kSafetyOnly);
    }

    ErrorCode Init(void (*change)(OrchestratorConfig&))
    {
        OrchestratorConfig changed = SampleBackbone();
        change(changed);
        return backbone.Init(changed, now).Error();
    }

    FakeSwitch         hal {};
    TsnOrchestrator    backbone { hal };
    OrchestratorConfig config { SampleBackbone() };
    u64                now { 1000U * kMs };
    u16                sequence { 0U };
    u32                passed { 0U };
};

} // namespace

// ─── Configuration ───────────────────────────────────────────────────────────

TEST_F(Backbone, AWrongConfigurationNeverReachesTheSwitch)
{
    using C                 = OrchestratorConfig;
    const ErrorCode invalid = ErrorCode::kInvalidArgument;
    EXPECT_EQ(Init([](C& c) { c.portCount = 0U; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.portCount = kMaxSwitchPorts + 1U; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.streamCount = kMaxFrerStreams + 1U; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.filterCount = kMaxStreamFilters + 1U; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.confirmCount = 0U; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.confirmCount = 17U; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.startTimeoutNs = 0U; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.activationLeadNs = 0U; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.checkPeriodNs = 0U; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.maxTickGapNs = 0U; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.recoveryTimeNs = 3601U * kNsPerSecond; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.ports[1U].port = 1U; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.ports[1U].port = 8U; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.ports[1U].schedule.entryCount = 0U; }), ErrorCode::kGclEmpty);
    EXPECT_EQ(Init([](C& c) { c.ports[1U].traffic[7U].deadlineNs = 900000U; }),
              ErrorCode::kDeadlineViolation);
    EXPECT_EQ(Init([](C& c) { c.streams[1U].handle = 10U; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.streams[1U].paths = 1U; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.filterCount = 2U; c.filters[1U] = c.filters[0U]; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.filters[0U].maxFrameBytes = 0U; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.filters[0U].maxFrameBytes = 1543U; c.filters[0U].burstBytes = 2000U; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.filters[0U].rateKbps = 0U; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.filters[0U].burstBytes = 127U; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.filters[0U].vlanId = 4095U; }), invalid);
    EXPECT_EQ(Init([](C& c) { c.ptp = PtpConfig {}; }), invalid);
    EXPECT_EQ(hal.calls, 0);
    EXPECT_EQ(backbone.State(), OrchestratorState::kUninitialised);
    EXPECT_EQ(Init([](C&) {}), ErrorCode::kOk);
}

TEST_F(Backbone, AFailingSwitchKeepsTheBackboneUninitialised)
{
    for (bool FakeSwitch::*failure : { &FakeSwitch::failInit, &FakeSwitch::failRate,
                                       &FakeSwitch::failFilter, &FakeSwitch::failRegister })
    {
        hal.*failure = true;
        EXPECT_ERR(backbone.Init(config, now), kHalFailed);
        EXPECT_EQ(backbone.State(), OrchestratorState::kUninitialised);
        EXPECT_ERR(backbone.Start(now), kNotPermitted);
        EXPECT_ERR(backbone.Stop(now), kNotPermitted);
        EXPECT_ERR(backbone.Tick(now), kNotInitialised);
        hal.*failure = false;
    }
    EXPECT_OK(backbone.Init(config, now));
}

/// Init() checks a schedule twice: with the whole configuration before the first access to the
/// switch, and when it is stored. Here the memory changes in between.
TEST_F(Backbone, AScheduleThatChangesDuringInitIsRefused)
{
    hal.damaged = &config.ports[1U].schedule;
    EXPECT_ERR(backbone.Init(config, now), kGclEmpty);
    EXPECT_EQ(backbone.State(), OrchestratorState::kUninitialised);
    EXPECT_ERR(backbone.Start(now), kNotPermitted);
    EXPECT_TRUE(hal.ports.empty());
}

TEST_F(Backbone, CanBeInitialisedAnyNumberOfTimes)
{
    for (u32 i = 0U; i < 50U; ++i)
    {
        ASSERT_OK(backbone.Init(config, now));
        ASSERT_OK(backbone.AddMacsecChannel(MacsecChannelConfig {}));
    }
    ASSERT_OK(backbone.Start(now));
    ASSERT_EQ(Run(10U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kRunning);
    EXPECT_EQ(backbone.Redundancy().StreamCount(), 2U);
    EXPECT_ERR(backbone.Init(config, now), kNotPermitted);
}

TEST_F(Backbone, SetsUpMacsecOnlyBeforeTheStart)
{
    MacsecChannelConfig channel {};
    EXPECT_ERR(backbone.AddMacsecChannel(channel), kNotPermitted);
    ASSERT_OK(backbone.Init(config, now));
    channel.channel = kMaxMacsecChannels;
    EXPECT_ERR(backbone.AddMacsecChannel(channel), kInvalidArgument);
    channel.channel = 4U;
    channel.key[0U] = 1U;
    hal.failMacsec  = true;
    EXPECT_ERR(backbone.AddMacsecChannel(channel), kHalFailed);
    hal.failMacsec = false;
    ASSERT_OK(backbone.AddMacsecChannel(channel));
    EXPECT_ERR(backbone.AddMacsecChannel(channel), kInvalidArgument);
    channel.channel = 6U;
    ASSERT_OK(backbone.AddMacsecChannel(channel));
    EXPECT_ERR(backbone.AddMacsecChannel(channel), kInvalidArgument);
    ASSERT_OK(backbone.Start(now));
    channel.channel = 5U;
    EXPECT_ERR(backbone.AddMacsecChannel(channel), kNotPermitted);

    MacsecKey next {};
    next[0U] = 2U;
    EXPECT_OK(backbone.RotateMacsecKey(4U, next));
    EXPECT_EQ(hal.keys[4U][0U], 2U);
    EXPECT_EQ(hal.keys[6U][0U], 1U);
    EXPECT_ERR(backbone.RotateMacsecKey(5U, next), kInvalidArgument);
}

// ─── Start-up ────────────────────────────────────────────────────────────────

TEST_F(Backbone, NoInitDuringTheStartAndTheOperation)
{
    const auto refused = [this](OrchestratorState state)
    {
        const int calls = hal.calls;
        EXPECT_EQ(backbone.State(), state);
        EXPECT_ERR(backbone.Init(config, now), kNotPermitted);
        EXPECT_EQ(backbone.State(), state);
        EXPECT_EQ(hal.calls, calls);
    };
    hal.clockNs = kEpoch;
    ASSERT_OK(backbone.Init(config, now));
    ASSERT_OK(backbone.Start(now));
    refused(OrchestratorState::kSynchronising);
    EXPECT_EQ(Run(1U), ErrorCode::kOk);
    refused(OrchestratorState::kArming);
    EXPECT_EQ(Run(4U), ErrorCode::kOk);
    refused(OrchestratorState::kRunning);
    EXPECT_EQ(Run(100U, 1U), ErrorCode::kOk);
    refused(OrchestratorState::kDegraded);
    ASSERT_OK(backbone.Stop(now));
    EXPECT_OK(backbone.Init(config, now));
}

TEST_F(Backbone, WaitsForThePortThatStartsLast)
{
    config.ports[1U].schedule.baseTime = ToTimestamp(kEpoch + (20U * kMs));
    hal.clockNs                        = kEpoch;
    ASSERT_OK(backbone.Init(config, now));
    ASSERT_OK(backbone.Start(now));
    EXPECT_EQ(Run(10U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kArming);
    EXPECT_TRUE(backbone.Gates().IsActive(1U));
    EXPECT_TRUE(backbone.Gates().IsPending(3U));
    EXPECT_EQ(Run(11U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kRunning);
}

TEST_F(Backbone, StartsInTheRightOrder)
{
    hal.clockNs = kEpoch;
    ASSERT_OK(backbone.Init(config, now));
    EXPECT_ERR(backbone.Tick(now), kNotInitialised);
    ASSERT_OK(backbone.Start(now));
    EXPECT_ERR(backbone.Start(now), kNotPermitted);
    EXPECT_EQ(backbone.State(), OrchestratorState::kSynchronising);
    EXPECT_TRUE(hal.ports.empty());
    EXPECT_EQ(Run(1U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kArming);
    EXPECT_EQ(hal.ports.size(), 2U);
    EXPECT_EQ(Run(1U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kArming);
    EXPECT_EQ(Run(3U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kRunning);
    EXPECT_TRUE(backbone.Gates().IsActive(1U));
    EXPECT_TRUE(backbone.Gates().IsActive(3U));
}

TEST_F(Backbone, LocksToItsSourceBeforeTheSchedulesStart)
{
    config.ptp   = SampleClock();
    hal.driftPpb = 30000;
    ASSERT_OK(backbone.Init(config, now));
    ASSERT_OK(backbone.Start(now));
    ASSERT_OK(backbone.OnPdelay(PdelayMeasurement { ToTimestamp(0U), ToTimestamp(0U),
                                                    ToTimestamp(500U), ToTimestamp(1300U) }));
    u16 number = 0U;
    for (u32 i = 0U; (i < 30U) && (backbone.State() != OrchestratorState::kRunning); ++i)
    {
        EXPECT_EQ(Run(125U), ErrorCode::kOk);
        EXPECT_EQ(hal.ports.empty(), !backbone.Clock().TimeValid());
        ++number;
        EXPECT_OK(backbone.OnSync(
            SyncMeasurement { Source(), number, ToTimestamp((kEpoch + now) - 400U), 0,
                              ToTimestamp(hal.clockNs) },
            now));
    }
    EXPECT_EQ(backbone.State(), OrchestratorState::kRunning);

    // Without its source, the clock bridges some time. Then the safe state follows.
    EXPECT_EQ(Run(400U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kDegraded);
    EXPECT_NE(backbone.Findings() & Finding::kHoldover, 0U);
    EXPECT_EQ(Run(2000U), ErrorCode::kHoldoverExpired);
    EXPECT_EQ(backbone.State(), OrchestratorState::kSafeState);
    EXPECT_TRUE(OnlySafetyPasses(1U));
    EXPECT_TRUE(OnlySafetyPasses(3U));
}

TEST_F(Backbone, WithoutATimeSourceOnlyTheSafetyClassPasses)
{
    config.ptp = SampleClock();
    ASSERT_OK(backbone.Init(config, now));
    ASSERT_OK(backbone.Start(now));
    EXPECT_EQ(Run(5000U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kSynchronising);
    EXPECT_EQ(Run(5U), ErrorCode::kNotSynchronised);
    EXPECT_EQ(backbone.State(), OrchestratorState::kSafeState);
    EXPECT_TRUE(OnlySafetyPasses(1U));
}

TEST_F(Backbone, AScheduleThatNeverStartsLeadsToTheSafeState)
{
    hal.clockNs = kEpoch;
    ASSERT_OK(backbone.Init(config, now));
    ASSERT_OK(backbone.Start(now));
    hal.stuck = true;
    EXPECT_EQ(Run(4U), ErrorCode::kOk);
    EXPECT_EQ(Run(5U), ErrorCode::kHalTimeout);
    hal.stuck = false;
    EXPECT_EQ(Run(10U), ErrorCode::kHalTimeout);
    EXPECT_EQ(backbone.State(), OrchestratorState::kSafeState);
    EXPECT_TRUE(OnlySafetyPasses(1U));
}

TEST_F(Backbone, AnUnreadableClockAtTheStartLeadsToTheSafeState)
{
    ASSERT_OK(backbone.Init(config, now));
    ASSERT_OK(backbone.Start(now));
    hal.failReadClock = true;
    EXPECT_EQ(Run(5U), ErrorCode::kHalFailed);
    EXPECT_EQ(backbone.State(), OrchestratorState::kSafeState);
    EXPECT_TRUE(OnlySafetyPasses(1U));
}

TEST_F(Backbone, LosingTheTimeWhileArmingLeadsToTheSafeState)
{
    config.ptp = SampleClock();
    ASSERT_OK(backbone.Init(config, now));
    ASSERT_OK(backbone.Start(now));
    ASSERT_OK(backbone.OnPdelay(PdelayMeasurement { ToTimestamp(0U), ToTimestamp(0U),
                                                    ToTimestamp(500U), ToTimestamp(1300U) }));
    for (u16 i = 0U; i < 6U; ++i)
    {
        EXPECT_OK(backbone.OnSync(
            SyncMeasurement { Source(), i, ToTimestamp((kEpoch + now) - 400U), 0,
                              ToTimestamp(hal.clockNs) },
            now));
    }
    ASSERT_TRUE(backbone.Clock().TimeValid());
    EXPECT_EQ(Run(1U), ErrorCode::kOk);
    ASSERT_EQ(backbone.State(), OrchestratorState::kArming);
    now += 10U * kNsPerSecond;
    EXPECT_EQ(Run(1U), ErrorCode::kNotSynchronised);
    EXPECT_EQ(backbone.State(), OrchestratorState::kSafeState);
}

// ─── Reduced margin and recovery ─────────────────────────────────────────────

TEST_F(Backbone, RunsWithoutFindings)
{
    Start();
    passed = 0U;
    EXPECT_EQ(Run(20000U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kRunning);
    EXPECT_EQ(backbone.Findings(), 0U);
    EXPECT_EQ(passed, 20000U);
    EXPECT_EQ(backbone.LogCount(), 4U); // ready, synchronising, arming, running
}

TEST_F(Backbone, SilenceBeforeTheStartIsNoFinding)
{
    hal.clockNs = kEpoch;
    ASSERT_OK(backbone.Init(config, now));
    now += kNsPerSecond;
    ASSERT_OK(backbone.Start(now));
    EXPECT_EQ(Run(4U, 0U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kRunning);
    EXPECT_EQ(Run(100U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kRunning);
}

TEST_F(Backbone, ALostPathReducesTheMarginButNotTheService)
{
    Start();
    passed = 0U;
    EXPECT_EQ(Run(1000U, 1U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kDegraded);
    EXPECT_EQ(backbone.Findings(), Finding::kRedundancy);
    EXPECT_EQ(passed, 1000U);
    EXPECT_FALSE(OnlySafetyPasses(1U));

    // After the return of the path, at most one test period and the recovery time pass.
    EXPECT_EQ(Run(400U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kDegraded);
    EXPECT_EQ(Run(200U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kRunning);
}

TEST_F(Backbone, RejectedFramesNeverLeadToTheSafeState)
{
    Start();
    for (u32 i = 0U; i < 1000U; ++i)
    {
        hal.authFailures[4U] += 1000U;
        hal.drops[20U] += 1000U;
        ASSERT_EQ(Run(5U), ErrorCode::kOk);
    }
    EXPECT_EQ(backbone.State(), OrchestratorState::kDegraded);
    EXPECT_EQ(backbone.Findings(), Finding::kAuthFailures | Finding::kFilterDrops);
    // The attack ends. The old count does not matter any more.
    EXPECT_EQ(Run(600U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kRunning);
    // The attack has left two entries in the log, not one per frame.
    EXPECT_EQ(backbone.LogCount(), 6U);
}

TEST_F(Backbone, ToleratesTheConfiguredNumberOfRejectedFrames)
{
    config.maxAuthFailures = 3U;
    config.maxFilterDrops  = 5U;
    hal.authFailures[4U]   = 100U; // From an earlier operation.
    Start();
    for (u32 i = 0U; i < 20U; ++i)
    {
        hal.authFailures[4U] += 3U;
        hal.drops[20U] += 5U;
        ASSERT_EQ(Run(10U), ErrorCode::kOk);
        ASSERT_EQ(backbone.State(), OrchestratorState::kRunning);
    }
    hal.authFailures[4U] = 2U; // The counter started again.
    ASSERT_EQ(Run(10U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kRunning);
    hal.authFailures[4U] += 4U;
    ASSERT_EQ(Run(10U), ErrorCode::kOk);
    EXPECT_EQ(backbone.Findings(), Finding::kAuthFailures);
}

TEST_F(Backbone, NoticesALateCall)
{
    Start();
    now += 5U * kMs;
    EXPECT_EQ(Run(1U), ErrorCode::kOk);
    EXPECT_EQ(backbone.Findings(), Finding::kLateTick);
    EXPECT_EQ(backbone.State(), OrchestratorState::kDegraded);
}

TEST_F(Backbone, ATimeThatRunsBackwardsLeadsToTheSafeState)
{
    Start();
    now -= 2U * kMs;
    EXPECT_EQ(Run(1U), ErrorCode::kInvalidArgument);
    EXPECT_EQ(backbone.State(), OrchestratorState::kSafeState);
}

// ─── Faults of the switch ────────────────────────────────────────────────────

TEST_F(Backbone, AConfirmedWrongScheduleLeadsToTheSafeState)
{
    Start();
    hal.ports[3U].running.gcl[2U].gates = 0x8FU;
    // Two ports in turn, then three failed checks in a row: at most (2 + 3) * 10 ms.
    u64 needed = 0U;
    while ((Run(1U) == ErrorCode::kOk) && (needed < 1000U))
    {
        ++needed;
    }
    EXPECT_LE(needed, 50U);
    EXPECT_GE(needed, 20U);
    EXPECT_EQ(backbone.Reason(), ErrorCode::kScheduleMismatch);
    EXPECT_EQ(Run(10U), ErrorCode::kScheduleMismatch);
    EXPECT_TRUE(OnlySafetyPasses(1U));
    EXPECT_TRUE(OnlySafetyPasses(3U));
}

TEST_F(Backbone, ASingleFailedReadOnlyReducesTheMargin)
{
    Start();
    hal.failRead = true;
    EXPECT_EQ(Run(20U), ErrorCode::kOk);
    hal.failRead = false;
    EXPECT_EQ(backbone.State(), OrchestratorState::kDegraded);
    EXPECT_NE(backbone.Findings() & Finding::kHardware, 0U);
    EXPECT_EQ(Run(520U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kRunning);
}

TEST_F(Backbone, EveryPersistentFailureOfTheSwitchLeadsToTheSafeState)
{
    for (bool FakeSwitch::*failure :
         { &FakeSwitch::failRead, &FakeSwitch::failAuthCounter, &FakeSwitch::failDrops })
    {
        Start();
        hal.*failure = true;
        u32 needed   = 0U;
        while ((Run(1U) == ErrorCode::kOk) && (needed < 1000U))
        {
            ++needed;
        }
        EXPECT_LE(needed, 30U); // Three checks, one every 10 ms
        EXPECT_GE(needed, 20U);
        hal.*failure = false;
        EXPECT_EQ(Run(20U), ErrorCode::kHalFailed);
        EXPECT_EQ(backbone.State(), OrchestratorState::kSafeState);
        EXPECT_TRUE(OnlySafetyPasses(1U));
    }
    config.streams[0U].recoveryInSwitch = true;
    config.streams[0U].minFramesPerTest = 0U;
    Start();
    hal.failFrerCounters = true;
    EXPECT_EQ(Run(200U), ErrorCode::kHalFailed);
}

// ─── Safe state ──────────────────────────────────────────────────────────────

TEST_F(Backbone, TheSafeStateEndsOnlyThroughInit)
{
    Start();
    ASSERT_OK(backbone.Stop(now));
    EXPECT_EQ(Run(2000U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kSafeState);
    EXPECT_TRUE(OnlySafetyPasses(1U));
    EXPECT_TRUE(OnlySafetyPasses(3U));
    EXPECT_ERR(backbone.Stop(now), kNotPermitted);
    EXPECT_ERR(backbone.Start(now), kNotPermitted);
    EXPECT_ERR(backbone.UpdateSchedule(SamplePort(1U), now), kNotPermitted);

    // Redundant copies are still removed.
    passed = 0U;
    EXPECT_EQ(Run(100U), ErrorCode::kOk);
    EXPECT_EQ(passed, 100U);

    // A wrong configuration does not end the supervision of the safe state.
    EXPECT_NE(Init([](OrchestratorConfig& c) { c.portCount = 0U; }), ErrorCode::kOk);
    EXPECT_NE(Init([](OrchestratorConfig& c) { c.filters[0U].rateKbps = 0U; }), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kSafeState);
    // Single faults are repaired, any number of them.
    for (u32 i = 0U; i < 20U; ++i)
    {
        const u8 port                          = ((i % 2U) == 0U) ? u8 { 1U } : u8 { 3U };
        hal.ports[port].running.gcl[0U].gates = 0xFFU;
        EXPECT_EQ(Run(40U), ErrorCode::kOk);
        ASSERT_EQ(backbone.State(), OrchestratorState::kSafeState);
        ASSERT_TRUE(OnlySafetyPasses(port));
    }

    Start();
    EXPECT_FALSE(OnlySafetyPasses(1U));
}

TEST_F(Backbone, AFailingPortDoesNotKeepTheOthersFromTheSafeState)
{
    Start();
    hal.failingApplyPort = 1;
    ASSERT_OK(backbone.Stop(now));
    EXPECT_EQ(Run(3U), ErrorCode::kOk);
    EXPECT_TRUE(OnlySafetyPasses(3U));
    EXPECT_EQ(backbone.State(), OrchestratorState::kFault);
    EXPECT_FALSE(OnlySafetyPasses(1U));
}

TEST_F(Backbone, TriesTheSafeScheduleAgain)
{
    Start();
    hal.failingApplyPort = 1;
    ASSERT_OK(backbone.Stop(now));
    EXPECT_EQ(Run(1U), ErrorCode::kOk);
    hal.failingApplyPort = -1;
    EXPECT_EQ(Run(20U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kSafeState);
    EXPECT_TRUE(OnlySafetyPasses(1U));
    EXPECT_TRUE(OnlySafetyPasses(3U));
}

TEST_F(Backbone, ASwitchThatDoesNotFollowLeadsToTheFault)
{
    Start();
    hal.stuck = true;
    hal.ports[1U].running.gcl[0U].gates = 0U;
    EXPECT_EQ(Run(200U), ErrorCode::kScheduleMismatch);
    EXPECT_EQ(backbone.State(), OrchestratorState::kFault);
    EXPECT_ERR(backbone.Stop(now), kNotPermitted);
    const int calls = hal.calls;
    EXPECT_EQ(Run(100U), ErrorCode::kScheduleMismatch);
    EXPECT_EQ(hal.calls, calls);

    hal.stuck = false;
    Start();
}

TEST_F(Backbone, AnUnreadableSwitchInTheSafeStateLeadsToTheFault)
{
    Start();
    ASSERT_OK(backbone.Stop(now));
    EXPECT_EQ(Run(20U), ErrorCode::kOk);
    hal.failRead = true;
    EXPECT_EQ(Run(100U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kFault);
}

// ─── Change of a schedule ────────────────────────────────────────────────────

TEST_F(Backbone, ChangesAScheduleDuringOperation)
{
    Start();
    PortConfig next                  = SamplePort(1U);
    next.schedule.gcl[0U].intervalNs = 50000U;
    next.schedule.gcl[2U].intervalNs = 850000U;
    ASSERT_OK(backbone.UpdateSchedule(next, now));
    EXPECT_EQ(Run(100U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kRunning);
    EXPECT_EQ(hal.ports[1U].running.gcl[0U].intervalNs, 50000U);
    EXPECT_TRUE(backbone.Gates().IsActive(1U));

    next.schedule.gcl[0U].gates = 0U;
    EXPECT_ERR(backbone.UpdateSchedule(next, now), kSafetyWindowAbsent);
    EXPECT_EQ(Run(100U), ErrorCode::kOk);
    EXPECT_EQ(backbone.State(), OrchestratorState::kRunning);
}

TEST_F(Backbone, AWaitingPortDoesNotDelayTheCheckOfTheOthers)
{
    config.activationLeadNs = 200U * kMs;
    hal.clockNs             = kEpoch;
    ASSERT_OK(backbone.Init(config, now));
    ASSERT_OK(backbone.Start(now));
    ASSERT_EQ(Run(210U), ErrorCode::kOk);
    ASSERT_EQ(backbone.State(), OrchestratorState::kRunning);
    ASSERT_OK(backbone.UpdateSchedule(SamplePort(1U), now));
    hal.ports[3U].running.gcl[2U].gates = 0x8FU;
    u64 needed                          = 0U;
    while ((Run(1U) == ErrorCode::kOk) && (needed < 1000U))
    {
        ++needed;
    }
    // Two ports in turn, then three failed checks in a row: at most (2 + 3) * 10 ms.
    EXPECT_LE(needed, 50U);
    EXPECT_EQ(backbone.Reason(), ErrorCode::kScheduleMismatch);
}

TEST_F(Backbone, ALostChangeOfAScheduleLeadsToTheSafeState)
{
    Start();
    hal.failingApplyPort = 1;
    PortConfig next      = SamplePort(1U);
    next.schedule.gcl[1U].gates = 0x20U;
    EXPECT_ERR(backbone.UpdateSchedule(next, now), kHalFailed);
    hal.failingApplyPort = -1;
    EXPECT_EQ(Run(60U), ErrorCode::kScheduleMismatch);
    EXPECT_EQ(backbone.State(), OrchestratorState::kSafeState);
}

// ─── Any sequence of faults ──────────────────────────────────────────────────

/// Random faults of the switch, 3,000 operations of 400 ms. A wrong schedule never stays
/// unnoticed longer than the checks need, and the safe state never passes other traffic.
TEST_F(Backbone, KeepsItsPromisesUnderRandomFaults)
{
    std::mt19937 random(26262U);
    u32          safe     = 0U;
    u32          faults   = 0U;
    u32          degraded = 0U;
    for (u32 round = 0U; round < 3000U; ++round)
    {
        Start();
        const u32 faultAt = random() % 200U;
        const u32 length  = 1U + (random() % 100U);
        const u32 kind    = random() % 8U;
        const u8  port    = ((random() % 2U) != 0U) ? u8 { 1U } : u8 { 3U };
        u32       wrong   = 0U; // Time with a wrong schedule while the state says otherwise
        for (u32 ms = 0U; ms < 400U; ++ms)
        {
            const bool active  = (ms >= faultAt) && (ms < (faultAt + length));
            hal.failRead        = active && (kind == 0U);
            hal.failPending     = active && (kind == 1U);
            hal.failReadClock   = active && (kind == 2U);
            hal.failAuthCounter = active && (kind == 3U);
            hal.failingApplyPort = (active && ((kind == 4U) || (kind == 5U))) ? port : -1;
            hal.stuck            = active && (kind == 6U);
            if ((ms == faultAt) && (kind >= 4U))
            {
                hal.ports[port].running.gcl[0U].gates = static_cast<GateMask>(random() | 1U);
            }
            (void)Run(1U);

            const OrchestratorState state = backbone.State();
            const bool operating =
                (state == OrchestratorState::kRunning) || (state == OrchestratorState::kDegraded);
            const bool asPlanned = hal.ports[port].running.gcl[0U].gates == kSafetyOnly;
            wrong                = (operating && (!asPlanned)) ? (wrong + 1U) : 0U;
            ASSERT_LE(wrong, 50U) << "round " << round;
            if (state == OrchestratorState::kFault)
            {
                break;
            }
        }
        hal.failRead = hal.failPending = hal.failReadClock = hal.failAuthCounter = false;
        hal.stuck            = false;
        hal.failingApplyPort = -1;
        (void)Run(50U);
        switch (backbone.State())
        {
        case OrchestratorState::kSafeState:
            ASSERT_TRUE(OnlySafetyPasses(1U) && OnlySafetyPasses(3U)) << "round " << round;
            ++safe;
            break;
        case OrchestratorState::kFault:
            ++faults;
            break;
        case OrchestratorState::kDegraded:
            ++degraded;
            break;
        default:
            ASSERT_EQ(backbone.State(), OrchestratorState::kRunning);
            break;
        }
        if ((backbone.State() == OrchestratorState::kRunning)
            || (backbone.State() == OrchestratorState::kDegraded))
        {
            ASSERT_OK(backbone.Stop(now));
        }
    }
    // Every outcome has occurred.
    EXPECT_GT(safe, 500U);
    EXPECT_GT(faults, 100U);
    EXPECT_GT(degraded, 100U);
}

// ─── Log ─────────────────────────────────────────────────────────────────────

TEST_F(Backbone, TheLogKeepsTheLatestEntriesInOrder)
{
    LogEntry entry {};
    EXPECT_ERR(backbone.GetLogEntry(0U, entry), kInvalidArgument);
    Start();
    ASSERT_OK(backbone.GetLogEntry(0U, entry));
    EXPECT_EQ(entry.to, OrchestratorState::kReady);
    ASSERT_OK(backbone.GetLogEntry(3U, entry));
    EXPECT_EQ(entry.from, OrchestratorState::kArming);
    EXPECT_EQ(entry.to, OrchestratorState::kRunning);

    for (u32 i = 0U; i < 40U; ++i)
    {
        now += 10U * kMs;
        (void)Run(520U);
    }
    ASSERT_EQ(backbone.LogCount(), TsnOrchestrator::kLogSize);
    u64 previous = 0U;
    for (std::size_t i = 0U; i < backbone.LogCount(); ++i)
    {
        ASSERT_OK(backbone.GetLogEntry(i, entry));
        EXPECT_GT(entry.timeNs, previous);
        previous = entry.timeNs;
    }
    EXPECT_EQ(entry.to, OrchestratorState::kRunning);
    ASSERT_OK(backbone.GetLogEntry(backbone.LogCount() - 2U, entry));
    EXPECT_EQ(entry.findings, Finding::kLateTick);
    EXPECT_ERR(backbone.GetLogEntry(backbone.LogCount(), entry), kInvalidArgument);
}
