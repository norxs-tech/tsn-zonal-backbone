// SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
// SPDX-FileCopyrightText: (c) 2026 norxs Technology LLC <contact@norxs.com>
/**
 * =====================================================================================
 * @file        test_support.hpp
 * @brief       Test equipment: a model of the switch with an oscillator that runs at its own
 *              rate, and values that the tests share.
 * @project     Deterministic TSN Zonal Backbone
 * @standards   GoogleTest
 * @author      norxs-lab
 * @copyright   (c) 2026 norxs Technology LLC. All rights reserved.
 * =====================================================================================
 */

#ifndef NORXS_TSN_TEST_SUPPORT_HPP
#define NORXS_TSN_TEST_SUPPORT_HPP

#include <array>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>

#include <gtest/gtest.h>

#include "norxs/tsn/TsnOrchestrator.hpp"

namespace test {

using namespace norxs::tsn;

constexpr u64 kMs = 1000000ULL;
constexpr u64 kUs = 1000ULL;

#define EXPECT_OK(expr) EXPECT_EQ((expr).Error(), ErrorCode::kOk)
#define ASSERT_OK(expr) ASSERT_EQ((expr).Error(), ErrorCode::kOk)
#define EXPECT_ERR(expr, code) EXPECT_EQ((expr).Error(), ErrorCode::code)

/// A CSV file with the values of a figure in docs/img, see tools/plot_results.py. The tests
/// write it to the working directory, and only if the variable NORXS_RESULTS exists.
class ResultFile
{
public:
    ResultFile(const char* name, const char* header)
    {
        if (std::getenv("NORXS_RESULTS") != nullptr)
        {
            const int file = ::open(name, O_WRONLY | O_CREAT | O_TRUNC, S_IRUSR | S_IWUSR);
            EXPECT_GE(file, 0) << name;
            file_ = (file >= 0) ? ::fdopen(file, "w") : nullptr;
            EXPECT_NE(file_, nullptr) << name;
        }
        if (file_ != nullptr)
        {
            std::fprintf(file_, "%s\n", header);
        }
    }
    ~ResultFile()
    {
        if (file_ != nullptr)
        {
            std::fclose(file_);
        }
    }
    ResultFile(const ResultFile&)            = delete;
    ResultFile& operator=(const ResultFile&) = delete;
    ResultFile(ResultFile&&)                 = delete;
    ResultFile& operator=(ResultFile&&)      = delete;

    void Add(u64 a, u64 b, u64 c)
    {
        if (file_ != nullptr)
        {
            std::fprintf(file_, "%llu,%llu,%llu\n", static_cast<unsigned long long>(a),
                         static_cast<unsigned long long>(b), static_cast<unsigned long long>(c));
        }
    }

private:
    std::FILE* file_ { nullptr };
};

/// The time of the tests: nanoseconds since the start, in a type that is easy to add up.
inline PtpTimestamp ToTimestamp(u64 ns)
{
    return PtpTimestamp { ns / kNsPerSecond, static_cast<u32>(ns % kNsPerSecond) };
}

inline u64 ToNs(const PtpTimestamp& time)
{
    return (time.seconds * kNsPerSecond) + time.nanoseconds;
}

class FakeSwitch final : public SwitchHal
{
public:
    // ─── Controls of the test ────────────────────────────────────────────────

    /// Let true time pass. The local clock runs with the error of its oscillator.
    void Advance(u64 ns)
    {
        fraction_ += static_cast<double>(ns) * static_cast<double>(driftPpb + ratePpb) / 1e9;
        const i64 whole = static_cast<i64>(fraction_);
        fraction_ -= static_cast<double>(whole);
        clockNs = static_cast<u64>(static_cast<i64>(clockNs + ns) + whole);
        for (auto& port : ports)
        {
            if (port.second.pending && (!stuck) && (clockNs >= ToNs(port.second.next.baseTime)))
            {
                port.second.running = port.second.next;
                port.second.pending = false;
            }
        }
    }

    /// The clock starts again at 0.
    void RestartClock()
    {
        clockNs   = 0U;
        ratePpb   = 0;
        steps     = 0;
        fraction_ = 0.0;
    }

    struct PortState
    {
        ScheduleParams running {};
        ScheduleParams next {};
        bool           pending { false };
    };

    u64  clockNs { 0U };
    i64  driftPpb { 0 };
    i32  ratePpb { 0 };
    int  steps { 0 };
    int  calls { 0 }; ///< Calls that change something in the switch
    int  inits { 0 };
    bool stuck { false }; ///< Schedules are accepted, but never start
    bool emptyRead { false }; ///< A read succeeds without a value
    bool wrongClock { false }; ///< The clock reports 1,000,000,000 ns within a second
    u8   portCount { 8U };

    /// Calls that fail.
    bool failInit { false }, failReadClock { false }, failRate { false }, failStep { false },
        failApply { false }, failPending { false }, failRead { false }, failFilter { false },
        failRegister { false }, failDeregister { false }, failFrerCounters { false },
        failMacsec { false }, failAuthCounter { false }, failDrops { false };
    int  failingApplyPort { -1 };

    /// Init() deletes the entries of this schedule, as an error in the memory could do it.
    ScheduleParams* damaged { nullptr };

    std::map<u8, PortState>       ports;
    std::map<u16, FrerCounters>   frer;
    std::map<u16, u64>            drops;
    std::map<u8, u64>             authFailures;
    std::vector<StreamFilter>     filters;
    std::map<u8, MacsecKey>       keys;

    // ─── SwitchHal ───────────────────────────────────────────────────────────

    Status Init() noexcept override
    {
        ++calls;
        ++inits;
        ports.clear();
        frer.clear();
        filters.clear();
        keys.clear();
        if (damaged != nullptr)
        {
            damaged->entryCount = 0U;
        }
        return Result(failInit);
    }
    u8 PortCount() const noexcept override { return portCount; }

    Status ReadClock(PtpTimestamp& time) const noexcept override
    {
        time = ToTimestamp(clockNs);
        time.nanoseconds = wrongClock ? static_cast<u32>(kNsPerSecond) : time.nanoseconds;
        return Result(failReadClock);
    }
    Status SetClockRate(i32 ppb) noexcept override
    {
        ++calls;
        ratePpb = failRate ? ratePpb : ppb;
        return Result(failRate);
    }
    Status StepClock(i64 deltaNs) noexcept override
    {
        ++calls;
        ++steps;
        clockNs += failStep ? 0U : static_cast<u64>(deltaNs);
        return Result(failStep);
    }

    Status ApplySchedule(u8 port, const ScheduleParams& schedule) noexcept override
    {
        ++calls;
        if (failApply || (failingApplyPort == port))
        {
            return Status::Err(ErrorCode::kHalFailed);
        }
        ports[port].next    = schedule;
        ports[port].pending = true;
        return Status::Ok();
    }
    Status IsSwapPending(u8 port, bool& pending) const noexcept override
    {
        const auto found = ports.find(port);
        pending          = (found != ports.end()) && found->second.pending;
        return Result(failPending);
    }
    Status ReadSchedule(u8 port, ScheduleParams& schedule) const noexcept override
    {
        const auto found = ports.find(port);
        if ((found != ports.end()) && (!emptyRead))
        {
            schedule = found->second.running;
        }
        return Result(failRead);
    }

    Status SetStreamFilter(const StreamFilter& filter) noexcept override
    {
        ++calls;
        filters.push_back(filter);
        return Result(failFilter);
    }
    Status GetStreamDrops(u16 handle, u64& value) const noexcept override
    {
        const auto found = drops.find(handle);
        value            = (found != drops.end()) ? found->second : 0ULL;
        return Result(failDrops);
    }

    Status RegisterFrerStream(const FrerStreamEntry& entry) noexcept override
    {
        ++calls;
        if (!failRegister)
        {
            frer[entry.handle] = FrerCounters {};
        }
        return Result(failRegister);
    }
    Status DeregisterFrerStream(u16 handle) noexcept override
    {
        ++calls;
        if (!failDeregister)
        {
            frer.erase(handle);
        }
        return Result(failDeregister);
    }
    Status GetFrerCounters(u16 handle, FrerCounters& counters) const noexcept override
    {
        const auto found = frer.find(handle);
        counters         = (found != frer.end()) ? found->second : FrerCounters {};
        return Result(failFrerCounters);
    }

    Status ConfigureMacsec(const MacsecChannelConfig& config) noexcept override
    {
        ++calls;
        keys[config.channel] = config.key;
        return Result(failMacsec);
    }
    Status RotateMacsecKey(u8 channel, const MacsecKey& key) noexcept override
    {
        ++calls;
        keys[channel] = key;
        return Result(failMacsec);
    }
    Status GetMacsecAuthFailures(u8 channel, u64& failures) const noexcept override
    {
        const auto found = authFailures.find(channel);
        failures         = (found != authFailures.end()) ? found->second : 0ULL;
        return Result(failAuthCounter);
    }

private:
    static Status Result(bool failed)
    {
        return failed ? Status::Err(ErrorCode::kHalFailed) : Status::Ok();
    }

    double fraction_ { 0.0 };
};

// ─── Configurations ──────────────────────────────────────────────────────────

/// 1 ms cycle at 1 Gbit/s: 30 us for the safety class alone, 100 us for the classes 4 and 5,
/// the rest for the classes 0 to 3.
inline PortConfig SamplePort(u8 port = 0U)
{
    PortConfig config {};
    config.port                 = port;
    config.linkMbps             = 1000U;
    config.traffic[7U]          = TrafficEnvelope { 128U, 256U, 2048U, 1050000ULL };
    config.traffic[5U]          = TrafficEnvelope { 1542U, 3084U, 20000U, 2000000ULL };
    config.schedule.cycleTimeNs = 1000000ULL;
    config.schedule.baseTime    = PtpTimestamp { 0ULL, 0U };
    config.schedule.entryCount  = 3U;
    config.schedule.gcl[0U]     = GclEntry { kSafetyOnly, 30000U };
    config.schedule.gcl[1U]     = GclEntry { 0x30U, 100000U };
    config.schedule.gcl[2U]     = GclEntry { 0x0FU, 870000U };
    return config;
}

inline const ClockIdentity& Source()
{
    static const ClockIdentity identity { { 0x02U, 0U, 0U, 0xFFU, 0xFEU, 0U, 0U, 0x01U } };
    return identity;
}

/// Sync every 125 ms, lock within 250 ns. The drift limit is 11/8 * 250 ns / 125 ms and the
/// change of the oscillator, rounded up.
inline PtpConfig SampleClock()
{
    PtpConfig config {};
    config.isGrandmaster    = false;
    config.grandmaster      = Source();
    config.syncIntervalNs   = 125000000U;
    config.syncTimeoutNs    = 375000000U;
    config.lockThresholdNs  = 250U;
    config.lockCount        = 4U;
    config.stepThresholdNs  = 100000U;
    config.maxRatePpb       = 200000U;
    config.maxPathDelayNs   = 2000U;
    config.holdoverDriftPpb = 5000U;
    config.holdoverBudgetNs = 10000U;
    return config;
}

inline FrerStreamEntry SampleStream(u16 handle = 10U)
{
    FrerStreamEntry entry {};
    entry.handle           = handle;
    entry.destinationMac   = { { 0x01U, 0x80U, 0xC2U, 0U, 0U, 0x0EU } };
    entry.vlanId           = 100U;
    entry.paths            = 2U;
    entry.recoveryInSwitch = false;
    entry.historyLength    = 32U;
    entry.resetTimeoutNs   = 100000000U;
    entry.pathTimeoutNs    = 20000000U;
    entry.testPeriodNs     = 50000000U;
    entry.maxMissingCopies = 2U;
    entry.minFramesPerTest = 40U;
    return entry;
}

} // namespace test

#endif // NORXS_TSN_TEST_SUPPORT_HPP
