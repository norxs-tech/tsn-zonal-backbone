// SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
// SPDX-FileCopyrightText: (c) 2026 norxs Technology LLC <contact@norxs.com>
/**
 * =====================================================================================
 * @file        test_PtpClockManager.cpp
 * @brief       Tests of the clock. The model of the switch has an oscillator with a rate error,
 *              so that the servo works in a closed loop.
 * @project     Deterministic TSN Zonal Backbone
 * @standards   GoogleTest, IEEE 802.1AS
 * @author      norxs-lab
 * @copyright   (c) 2026 norxs Technology LLC. All rights reserved.
 * =====================================================================================
 */

#include <algorithm>
#include <random>

#include "test_support.hpp"

using namespace test;

/// The counter of the rejected measurements. The test starts just below its largest value,
/// 2^32 - 1. The arguments of an explicit instantiation are exempt from access control, so the
/// test can set the private member.
struct Rejected
{
    using Type = u32 PtpClockManager::*;
    friend Type MemberOf(Rejected) noexcept;
};
template <typename Tag, typename Tag::Type member>
struct ExposeMember
{
    friend typename Tag::Type MemberOf(Tag) noexcept { return member; }
};
template struct ExposeMember<Rejected, &PtpClockManager::rejected_>;

namespace {

constexpr u64 kSyncNs    = 125U * kMs;
constexpr u32 kLinkDelay = 400U;

class Ptp : public ::testing::Test
{
protected:
    /// Let true time pass. The grandmaster shows true time plus a constant.
    void Advance(u64 ns)
    {
        now += ns;
        hal.Advance(ns);
    }
    u64 MasterNs() const { return kEpoch + now; }
    i64 Deviation() const { return static_cast<i64>(hal.clockNs) - static_cast<i64>(MasterNs()); }

    SyncMeasurement Measure(i64 errorNs = 0)
    {
        ++sequence;
        return SyncMeasurement { Source(), sequence,
                                 ToTimestamp(static_cast<u64>(
                                     static_cast<i64>(MasterNs() - kLinkDelay - 50U) - errorNs)),
                                 50, ToTimestamp(hal.clockNs) };
    }
    ErrorCode Sync(i64 errorNs = 0) { return clock.OnSync(Measure(errorNs), now).Error(); }

    PdelayMeasurement Pdelay(u32 delay, u32 turnaround = 500000U) const
    {
        return PdelayMeasurement { ToTimestamp(1000U), ToTimestamp(kEpoch),
                                   ToTimestamp(kEpoch + turnaround),
                                   ToTimestamp(1000U + turnaround + (2U * delay)) };
    }

    void Start(i64 driftPpb = 20000)
    {
        hal.driftPpb = driftPpb;
        ASSERT_OK(clock.Init(config));
        ASSERT_OK(clock.OnPdelay(Pdelay(kLinkDelay)));
    }
    /// One Sync interval with a call of Tick() every 5 ms.
    ErrorCode Interval(bool sync = true, i64 errorNs = 0)
    {
        ErrorCode result = ErrorCode::kOk;
        for (u32 i = 0U; i < 25U; ++i)
        {
            Advance(5U * kMs);
            const ErrorCode ticked = clock.Tick(now).Error();
            result                 = (ticked != ErrorCode::kOk) ? ticked : result;
        }
        if (sync)
        {
            (void)Sync(errorNs);
        }
        return result;
    }
    void Lock()
    {
        for (u32 i = 0U; (i < 60U) && (clock.State() != PtpState::kLocked); ++i)
        {
            (void)Interval();
        }
        ASSERT_EQ(clock.State(), PtpState::kLocked);
        for (u32 i = 0U; i < 30U; ++i)
        {
            (void)Interval();
        }
        ASSERT_EQ(clock.State(), PtpState::kLocked);
    }

    static constexpr u64 kEpoch = 1700000000ULL * kNsPerSecond;

    FakeSwitch      hal {};
    PtpClockManager clock { hal };
    PtpConfig       config { SampleClock() };
    u64             now { 0U };
    u16             sequence { 0U };
};

constexpr u64 Ptp::kEpoch;

} // namespace

// ─── Configuration ───────────────────────────────────────────────────────────

TEST_F(Ptp, ChecksTheConfiguration)
{
    const auto check = [](void (*change)(PtpConfig&))
    {
        PtpConfig c = SampleClock();
        change(c);
        return PtpClockManager::Check(c).Error();
    };
    const ErrorCode invalid = ErrorCode::kInvalidArgument;
    const ErrorCode ok      = ErrorCode::kOk;
    EXPECT_EQ(check([](PtpConfig&) {}), ok);
    EXPECT_EQ(check([](PtpConfig& c) { c.syncIntervalNs = 999999U; c.syncTimeoutNs = 2000000U; }), invalid);
    EXPECT_EQ(check([](PtpConfig& c) { c.syncIntervalNs = 1000000001U; c.syncTimeoutNs = 2000000002U; }), invalid);
    EXPECT_EQ(check([](PtpConfig& c) { c.syncTimeoutNs = c.syncIntervalNs; }), invalid);
    EXPECT_EQ(check([](PtpConfig& c) { c.syncTimeoutNs = 4U * c.syncIntervalNs; }), ok);
    EXPECT_EQ(check([](PtpConfig& c) { c.syncTimeoutNs = (4U * c.syncIntervalNs) + 4U; }), invalid);
    EXPECT_EQ(check([](PtpConfig& c) { c.lockThresholdNs = 0U; }), invalid);
    EXPECT_EQ(check([](PtpConfig& c) { c.lockCount = 1U; }), invalid);
    EXPECT_EQ(check([](PtpConfig& c) { c.stepThresholdNs = 250U; c.holdoverBudgetNs = 251U; }), invalid);
    EXPECT_EQ(check([](PtpConfig& c) { c.stepThresholdNs = 100000001U; }), invalid);
    EXPECT_EQ(check([](PtpConfig& c) { c.maxRatePpb = 0U; }), invalid);
    EXPECT_EQ(check([](PtpConfig& c) { c.maxRatePpb = 1000001U; }), invalid);
    EXPECT_EQ(check([](PtpConfig& c) { c.maxPathDelayNs = 0U; }), invalid);
    EXPECT_EQ(check([](PtpConfig& c) { c.holdoverBudgetNs = c.lockThresholdNs; }), invalid);
    EXPECT_EQ(check([](PtpConfig& c) { c.holdoverBudgetNs = c.stepThresholdNs + 1U; }), invalid);
    EXPECT_EQ(check([](PtpConfig& c) { c.holdoverDriftPpb = 1000001U; }), invalid);
    // 11/8 * 250 ns / 125 ms = 2750 ppb
    EXPECT_EQ(check([](PtpConfig& c) { c.holdoverDriftPpb = 2749U; }), invalid);
    EXPECT_EQ(check([](PtpConfig& c) { c.holdoverDriftPpb = 2750U; }), ok);
    // A grandmaster needs none of the values.
    EXPECT_EQ(check([](PtpConfig& c) { c = PtpConfig {}; c.isGrandmaster = true; }), ok);
}

TEST_F(Ptp, RefusesWorkBeforeInit)
{
    EXPECT_ERR(clock.Tick(0U), kNotInitialised);
    EXPECT_ERR(clock.OnPdelay(Pdelay(1U)), kNotInitialised);
    EXPECT_ERR(clock.OnSync(Measure(), 0U), kNotPermitted);
    EXPECT_FALSE(clock.TimeValid());
    config.lockCount = 0U;
    EXPECT_ERR(clock.Init(config), kInvalidArgument);
    config       = SampleClock();
    hal.failRate = true;
    EXPECT_ERR(clock.Init(config), kHalFailed);
    EXPECT_ERR(clock.Tick(0U), kNotInitialised);
}

TEST_F(Ptp, TheGrandmasterIsItsOwnSource)
{
    config               = PtpConfig {};
    config.isGrandmaster = true;
    ASSERT_OK(clock.Init(config));
    EXPECT_TRUE(clock.TimeValid());
    EXPECT_EQ(clock.State(), PtpState::kGrandmaster);
    EXPECT_ERR(clock.OnSync(Measure(), 0U), kNotPermitted);
    EXPECT_OK(clock.Tick(1000U * kNsPerSecond));
    EXPECT_TRUE(clock.TimeValid());
    EXPECT_EQ(clock.UncertaintyNs(1000U * kNsPerSecond), 0U);
}

// ─── Path delay ──────────────────────────────────────────────────────────────

TEST_F(Ptp, MeasuresThePathDelay)
{
    ASSERT_OK(clock.Init(config));
    EXPECT_OK(clock.OnPdelay(Pdelay(400U)));
    EXPECT_EQ(clock.PathDelayNs(), 400U);
    EXPECT_OK(clock.OnPdelay(Pdelay(480U)));
    EXPECT_EQ(clock.PathDelayNs(), 410U); // An eighth of the difference.
    EXPECT_OK(clock.OnPdelay(Pdelay(2000U)));
    EXPECT_ERR(clock.OnPdelay(Pdelay(2001U)), kSampleRejected);
    EXPECT_EQ(clock.RejectedSamples(), 1U);
}

TEST_F(Ptp, TheCounterOfRejectedMeasurementsDoesNotWrap)
{
    ASSERT_OK(clock.Init(config));
    clock.*MemberOf(Rejected {}) = 0xFFFFFFFEU;
    EXPECT_ERR(clock.OnPdelay(Pdelay(2001U)), kSampleRejected);
    EXPECT_EQ(clock.RejectedSamples(), 0xFFFFFFFFU);
    EXPECT_ERR(clock.OnPdelay(Pdelay(2001U)), kSampleRejected);
    EXPECT_EQ(clock.RejectedSamples(), 0xFFFFFFFFU);
}

TEST_F(Ptp, RejectsImplausiblePathDelays)
{
    ASSERT_OK(clock.Init(config));
    PdelayMeasurement m = Pdelay(400U);
    m.responseReceived  = m.requestSent;
    EXPECT_ERR(clock.OnPdelay(m), kSampleRejected); // Shorter than the turnaround.
    m              = Pdelay(400U);
    m.responseSent = ToTimestamp(kEpoch - 1U);
    EXPECT_ERR(clock.OnPdelay(m), kSampleRejected);
    m.requestSent      = ToTimestamp(1000U);
    m.responseReceived = ToTimestamp(1100U);
    EXPECT_ERR(clock.OnPdelay(m), kSampleRejected); // The answer left before the request came.
    m                  = Pdelay(400U, 0U);
    m.responseReceived = ToTimestamp(999U);
    EXPECT_ERR(clock.OnPdelay(m), kSampleRejected);
    m                         = Pdelay(400U);
    m.requestSent.nanoseconds = 1000000000U;
    EXPECT_ERR(clock.OnPdelay(m), kSampleRejected);
    m                      = Pdelay(400U);
    m.responseSent.seconds = 0xFFFFFFFFFFFFULL;
    EXPECT_ERR(clock.OnPdelay(m), kSampleRejected);
    EXPECT_ERR(clock.OnPdelay(Pdelay(400U, 100000000U)), kSampleRejected); // Too slow.
    // A small negative result is the rate difference of the clocks: 500 us * 200 ppm.
    m                  = Pdelay(0U);
    m.responseReceived = ToTimestamp(1000U + 500000U - 200U);
    EXPECT_OK(clock.OnPdelay(m));
    EXPECT_EQ(clock.PathDelayNs(), 0U);
    m.responseReceived = ToTimestamp(1000U + 500000U - 204U);
    EXPECT_ERR(clock.OnPdelay(m), kSampleRejected);
}

// ─── Lock ────────────────────────────────────────────────────────────────────

TEST_F(Ptp, LocksFromAWrongTimeWithARateError)
{
    for (const i64 drift : { -90000, 0, 90000 })
    {
        hal.RestartClock();
        now = 0U;
        Start(drift);
        Lock();
        EXPECT_EQ(hal.steps, 1);
        for (u32 i = 0U; i < 100U; ++i)
        {
            (void)Interval();
            ASSERT_LE(std::llabs(Deviation()), 10) << drift;
        }
        EXPECT_NEAR(static_cast<double>(clock.RatePpb()), static_cast<double>(-drift), 100.0);
        EXPECT_EQ(clock.UncertaintyNs(now), 250U);
    }
}

TEST_F(Ptp, StaysLockedWithNoiseOfTheTimestamps)
{
    Start();
    Lock();
    std::mt19937 random(1588U);
    for (u32 i = 0U; i < 1000U; ++i)
    {
        (void)Interval(true, static_cast<i64>(random() % 81U) - 40);
        ASSERT_EQ(clock.State(), PtpState::kLocked);
        ASSERT_LE(static_cast<u64>(std::llabs(Deviation())), clock.UncertaintyNs(now));
    }
    EXPECT_EQ(clock.RejectedSamples(), 0U);
}

TEST_F(Ptp, NeedsTheConfiguredNumberOfGoodMeasurementsInARow)
{
    Start(0);
    hal.clockNs = MasterNs() + 5000U;
    EXPECT_EQ(Sync(), ErrorCode::kOk); // The path is known, but 5 us are no lock.
    EXPECT_EQ(clock.State(), PtpState::kLocking);
    hal.clockNs = MasterNs();
    for (u32 i = 0U; i < 3U; ++i)
    {
        EXPECT_EQ(Sync(), ErrorCode::kOk);
    }
    EXPECT_EQ(clock.State(), PtpState::kLocking);
    EXPECT_FALSE(clock.TimeValid());
    EXPECT_EQ(Sync(251), ErrorCode::kOk);
    for (u32 i = 0U; i < 3U; ++i)
    {
        EXPECT_EQ(Sync(250), ErrorCode::kOk);
    }
    EXPECT_EQ(clock.State(), PtpState::kLocking);
    EXPECT_EQ(Sync(-250), ErrorCode::kOk);
    EXPECT_EQ(clock.State(), PtpState::kLocked);
    EXPECT_TRUE(clock.TimeValid());
}

TEST_F(Ptp, IgnoresMeasurementsThatCannotBeUsed)
{
    ASSERT_OK(clock.Init(config));
    EXPECT_EQ(Sync(), ErrorCode::kSampleRejected); // The path delay is unknown.
    ASSERT_OK(clock.OnPdelay(Pdelay(kLinkDelay)));

    SyncMeasurement m  = Measure();
    m.grandmaster[7U]  = 2U;
    EXPECT_ERR(clock.OnSync(m, now), kSampleRejected);
    m                    = Measure();
    m.origin.nanoseconds = 1000000000U;
    EXPECT_ERR(clock.OnSync(m, now), kSampleRejected);
    m                = Measure();
    m.origin.seconds = 0xFFFFFFFFFFFFULL;
    EXPECT_ERR(clock.OnSync(m, now), kSampleRejected);
    m              = Measure();
    m.correctionNs = 1000000001;
    EXPECT_ERR(clock.OnSync(m, now), kSampleRejected);
    m.correctionNs = -1000000001;
    EXPECT_ERR(clock.OnSync(m, now), kSampleRejected);
    EXPECT_EQ(clock.State(), PtpState::kFreeRun);
    EXPECT_EQ(hal.steps, 0);

    m = Measure();
    EXPECT_OK(clock.OnSync(m, now));
    EXPECT_ERR(clock.OnSync(m, now), kSampleRejected); // The same message again.
    EXPECT_EQ(clock.RejectedSamples(), 7U);
}

TEST_F(Ptp, LimitsTheRate)
{
    config.maxRatePpb = 100000U;
    Start(0);
    hal.clockNs = MasterNs() + 90000U; // 720 ppm for a correction within one interval
    EXPECT_EQ(Sync(), ErrorCode::kOk);
    EXPECT_EQ(clock.RatePpb(), -100000);
    EXPECT_EQ(hal.ratePpb, -100000);
    EXPECT_EQ(hal.steps, 0);
    hal.clockNs = MasterNs() - 90000U;
    for (u32 i = 0U; i < 3U; ++i)
    {
        EXPECT_EQ(Sync(), ErrorCode::kOk);
    }
    EXPECT_EQ(clock.RatePpb(), 100000);
}

// ─── Faulty source ───────────────────────────────────────────────────────────

TEST_F(Ptp, AWrongMeasurementDoesNotMoveALockedClock)
{
    Start();
    Lock();
    const i32 rate = hal.ratePpb;
    EXPECT_EQ(Sync(1000000), ErrorCode::kSampleRejected);
    EXPECT_EQ(Sync(-30000), ErrorCode::kSampleRejected);
    EXPECT_EQ(Sync(400), ErrorCode::kSampleRejected); // Slightly more than the uncertainty.
    EXPECT_EQ(hal.ratePpb, rate);
    EXPECT_EQ(hal.steps, 1);
    EXPECT_EQ(clock.State(), PtpState::kLocked);
    (void)Interval();
    EXPECT_EQ(clock.State(), PtpState::kLocked);
    EXPECT_LE(std::llabs(Deviation()), 20);
}

TEST_F(Ptp, NoMeasurementAboveTheBudgetIsFollowed)
{
    Start();
    Lock();
    // No call of Tick() for 5 s: the uncertainty is 25 us, the budget 10 us.
    Advance(5U * kNsPerSecond);
    EXPECT_EQ(Sync(20000), ErrorCode::kSampleRejected);
    EXPECT_ERR(clock.Tick(now), kHoldoverExpired);
}

/// A source that turns wrong is not followed. The time stays usable until the uncertainty
/// reaches the budget: (10 us - 250 ns) / 5 ppm = 1.95 s.
TEST_F(Ptp, AWrongSourceEndsTheValidityInsteadOfMovingTheClock)
{
    Start();
    Lock();
    const u64 since   = now;
    ErrorCode result  = ErrorCode::kOk;
    while (result == ErrorCode::kOk)
    {
        ASSERT_LE(static_cast<u64>(std::llabs(Deviation())), clock.UncertaintyNs(now));
        ASSERT_TRUE(clock.TimeValid());
        ASSERT_EQ(hal.steps, 1);
        result = Interval(true, 500000);
    }
    EXPECT_EQ(result, ErrorCode::kHoldoverExpired);
    EXPECT_GE(now - since, 1950U * kMs);
    EXPECT_LE(now - since, 1950U * kMs + kSyncNs);
}

TEST_F(Ptp, FollowsASlowErrorOnlyWithinTheUncertainty)
{
    // The source drifts away by 100 ppm. That is within the reach of the servo, but each
    // measurement deviates by more than the lock threshold.
    Start();
    Lock();
    ErrorCode result = ErrorCode::kOk;
    i64       error  = 0;
    for (u32 i = 0U; (i < 200U) && (result == ErrorCode::kOk); ++i)
    {
        error += 12500;
        result = Interval(true, error);
        if (clock.TimeValid())
        {
            ASSERT_LE(static_cast<u64>(std::llabs(Deviation())), clock.UncertaintyNs(now));
        }
    }
    EXPECT_EQ(result, ErrorCode::kHoldoverExpired);
}

// ─── Holdover ────────────────────────────────────────────────────────────────

TEST_F(Ptp, HoldoverKeepsTheLearntRate)
{
    Start(90000);
    Lock();
    const u64 since = now;
    (void)Interval(false);
    (void)Interval(false);
    (void)Interval(false);
    EXPECT_EQ(clock.State(), PtpState::kLocked);
    (void)Interval(false);
    EXPECT_EQ(clock.State(), PtpState::kHoldover);
    EXPECT_TRUE(clock.TimeValid());
    EXPECT_NEAR(static_cast<double>(hal.ratePpb), -90000.0, 100.0);
    EXPECT_EQ(clock.UncertaintyNs(now), 250U + ((now - since) / 200000U));

    ErrorCode result = ErrorCode::kOk;
    while (result == ErrorCode::kOk)
    {
        ASSERT_LE(std::llabs(Deviation()), 200);
        result = Interval(false);
    }
    EXPECT_EQ(result, ErrorCode::kHoldoverExpired);
    EXPECT_FALSE(clock.TimeValid());
    EXPECT_EQ(clock.State(), PtpState::kFreeRun);
    EXPECT_GE(now - since, 1950U * kMs);
    EXPECT_LE(now - since, 1950U * kMs + kSyncNs);
    EXPECT_EQ(Interval(false), ErrorCode::kOk); // Reported once.
}

TEST_F(Ptp, ACorrectionEndsWithTheTimeout)
{
    Start(0);
    Lock();
    // 200 ns in 125 ms are 1600 ppb: an eighth for the learned rate, half for the correction.
    const i32 learned = clock.RatePpb();
    EXPECT_EQ(Sync(-static_cast<i64>(clock.LastOffsetNs()) + 200), ErrorCode::kOk);
    EXPECT_NEAR(hal.ratePpb, learned - 1000, 50);
    Advance(376U * kMs);
    EXPECT_OK(clock.Tick(now));
    EXPECT_NEAR(hal.ratePpb, learned - 200, 50);
    EXPECT_EQ(clock.RatePpb(), hal.ratePpb);
}

TEST_F(Ptp, AfterADeviationTwoGoodMeasurementsEndTheHoldover)
{
    Start();
    Lock();
    for (u32 i = 0U; i < 4U; ++i)
    {
        (void)Interval(false);
    }
    ASSERT_EQ(clock.State(), PtpState::kHoldover);
    EXPECT_EQ(Sync(600), ErrorCode::kOk); // Plausible, but above the lock threshold
    EXPECT_EQ(clock.State(), PtpState::kHoldover);
    EXPECT_EQ(Sync(), ErrorCode::kOk);
    EXPECT_EQ(clock.State(), PtpState::kHoldover);
    EXPECT_EQ(Sync(), ErrorCode::kOk);
    EXPECT_EQ(clock.State(), PtpState::kLocked);
    EXPECT_EQ(clock.UncertaintyNs(now), 250U);
    // The product of a very long time and the drift would wrap around to almost 0.
    EXPECT_GT(clock.UncertaintyNs(now + 3689348814741911000ULL), config.holdoverBudgetNs);
}

TEST_F(Ptp, AStepForgetsTheLearntRate)
{
    Start(0);
    hal.clockNs = MasterNs() + 50000U;
    EXPECT_EQ(Sync(), ErrorCode::kOk);
    EXPECT_NE(clock.RatePpb(), 0);
    hal.clockNs = MasterNs() + 200000U;
    EXPECT_EQ(Sync(), ErrorCode::kOk);
    EXPECT_EQ(hal.steps, 1);
    EXPECT_EQ(hal.ratePpb, 0);
    EXPECT_EQ(Sync(), ErrorCode::kOk);
    EXPECT_EQ(clock.RatePpb(), 0);
}

TEST_F(Ptp, ReturnsFromHoldoverWithoutAStep)
{
    Start();
    Lock();
    hal.driftPpb += 3000; // The temperature changes while the source is missing.
    for (u32 i = 0U; i < 5U; ++i)
    {
        (void)Interval(false);
    }
    ASSERT_EQ(clock.State(), PtpState::kHoldover);
    ASSERT_GT(std::llabs(Deviation()), 1500);
    for (u32 i = 0U; (i < 30U) && (clock.State() != PtpState::kLocked); ++i)
    {
        ASSERT_EQ(Interval(), ErrorCode::kOk);
        ASSERT_TRUE(clock.TimeValid());
        ASSERT_LE(static_cast<u64>(std::llabs(Deviation())), clock.UncertaintyNs(now));
    }
    EXPECT_EQ(clock.State(), PtpState::kLocked);
    EXPECT_EQ(hal.steps, 1);
    EXPECT_EQ(clock.RejectedSamples(), 0U);
}

/// The bound for the learned rate that Check() demands: with the worst measurements that a
/// locked clock accepts, the true deviation stays below the uncertainty.
TEST_F(Ptp, TheUncertaintyCoversTheWorstLearntRate)
{
    // 2,750 ppb for the learned rate and 1,600 ppb for the change of the oscillator.
    config.holdoverDriftPpb = 4350U;
    std::mt19937     random(8021U);
    std::vector<u64> largest;
    std::vector<u64> stated;
    for (u32 round = 0U; round < 200U; ++round)
    {
        hal.RestartClock();
        now = 0U;
        Start(0);
        Lock();
        // The oscillator changes within the reach of the lock, then the source is silent.
        for (u32 i = 0U; i < 6U; ++i)
        {
            hal.driftPpb = static_cast<i64>(random() % 1601U) - 800;
            (void)Interval();
        }
        if (clock.State() != PtpState::kLocked)
        {
            continue;
        }
        for (std::size_t step = 0U; Interval(false) == ErrorCode::kOk; ++step)
        {
            const u64 deviation = static_cast<u64>(std::llabs(Deviation()));
            ASSERT_LE(deviation, clock.UncertaintyNs(now)) << round;
            if (step == largest.size())
            {
                largest.push_back(0U);
                stated.push_back(clock.UncertaintyNs(now));
            }
            largest[step] = std::max(largest[step], deviation);
        }
    }
    ResultFile results("holdover.csv", "time_ns,largest_deviation_ns,uncertainty_ns");
    for (std::size_t step = 0U; step < largest.size(); ++step)
    {
        results.Add((step + 1U) * kSyncNs, largest[step], stated[step]);
    }
}

TEST_F(Ptp, LocksAgainAfterTheHoldoverExpired)
{
    Start();
    Lock();
    while (Interval(false) == ErrorCode::kOk)
    {
    }
    hal.clockNs += 50U * kMs;
    Lock();
    EXPECT_EQ(hal.steps, 2);
    EXPECT_LE(std::llabs(Deviation()), 20);
}

TEST_F(Ptp, LosesTheProgressIfTheSourceVanishesBeforeTheLock)
{
    Start();
    EXPECT_EQ(Sync(), ErrorCode::kOk);
    EXPECT_EQ(clock.State(), PtpState::kLocking);
    for (u32 i = 0U; i < 4U; ++i)
    {
        (void)Interval(false);
    }
    EXPECT_EQ(clock.State(), PtpState::kFreeRun);
    EXPECT_EQ(clock.UncertaintyNs(~0ULL) > config.holdoverBudgetNs, true);
}

/// Times come from the network. With the sanitizers this shows that no value overflows.
TEST_F(Ptp, HandlesEveryValueOfAMessage)
{
    Start();
    std::mt19937_64 random(7U);
    const auto      any = [&random]() -> u64
    {
        const u64 value = random() >> (random() % 64U);
        return ((random() % 4U) == 0U) ? ~value : value;
    };
    const auto anyTime = [&any]() { return PtpTimestamp { any(), static_cast<u32>(any()) }; };
    for (u32 i = 0U; i < 200000U; ++i)
    {
        SyncMeasurement m = Measure();
        const u64 choice  = random();
        m.origin          = ((choice & 1U) != 0U) ? anyTime() : m.origin;
        m.received        = ((choice & 2U) != 0U) ? anyTime() : m.received;
        m.correctionNs    = ((choice & 4U) != 0U) ? static_cast<i64>(any()) : m.correctionNs;
        (void)clock.OnSync(m, any()).IsOk();
        (void)clock.OnPdelay(PdelayMeasurement { anyTime(), anyTime(), anyTime(), anyTime() }).IsOk();
        (void)clock.Tick(any()).IsOk();
        ASSERT_LE(std::abs(hal.ratePpb), 200000);
        ASSERT_LE(clock.PathDelayNs(), config.maxPathDelayNs);
    }
}

TEST_F(Ptp, ReportsErrorsOfTheClock)
{
    Start();
    // The time is not set while the rate is wrong.
    hal.failRate = true;
    EXPECT_EQ(Sync(), ErrorCode::kHalFailed);
    EXPECT_EQ(hal.steps, 0);
    hal.failRate = false;
    hal.failStep = true;
    EXPECT_EQ(Sync(), ErrorCode::kHalFailed);
    hal.failStep = false;
    Lock();
    hal.failRate = true;
    EXPECT_EQ(Sync(), ErrorCode::kHalFailed);
    Advance(376U * kMs);
    EXPECT_ERR(clock.Tick(now), kHalFailed);
}
