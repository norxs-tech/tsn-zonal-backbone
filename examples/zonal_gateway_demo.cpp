// SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
// SPDX-FileCopyrightText: (c) 2026 norxs Technology LLC <contact@norxs.com>
/**
 * =====================================================================================
 * @file        zonal_gateway_demo.cpp
 * @brief       Example for the host: a simulated switch is brought into operation, loses a
 *              path and then its schedule. The output shows bounds, states and log.
 * @project     Deterministic TSN Zonal Backbone
 * @standards   IEEE 802.1Q, IEEE 802.1CB
 * @author      norxs-lab
 * @copyright   (c) 2026 norxs Technology LLC. All rights reserved.
 * =====================================================================================
 */

#include <cstdio>
#include <memory>

#include "norxs/tsn/TsnOrchestrator.hpp"

using namespace norxs::tsn;

namespace {

constexpr u64 kMs = 1000000ULL;

/// A switch in memory. An integration talks to its device here.
class SimulatedSwitch final : public SwitchHal
{
public:
    void Advance(u64 ns)
    {
        clockNs_ += ns;
        if (pending_ && (clockNs_ >= ((next_.baseTime.seconds * kNsPerSecond) + next_.baseTime.nanoseconds)))
        {
            running_ = next_;
            pending_ = false;
        }
    }
    void Corrupt() { running_.gcl[0U].gates = kAllOpen; }

    Status Init() noexcept override { return Status::Ok(); }
    u8     PortCount() const noexcept override { return 1U; }
    Status ReadClock(PtpTimestamp& time) const noexcept override
    {
        time = PtpTimestamp { clockNs_ / kNsPerSecond, static_cast<u32>(clockNs_ % kNsPerSecond) };
        return Status::Ok();
    }
    Status SetClockRate(i32) noexcept override { return Status::Ok(); }
    Status StepClock(i64) noexcept override { return Status::Ok(); }
    Status ApplySchedule(u8, const ScheduleParams& schedule) noexcept override
    {
        next_    = schedule;
        pending_ = true;
        return Status::Ok();
    }
    Status IsSwapPending(u8, bool& pending) const noexcept override
    {
        pending = pending_;
        return Status::Ok();
    }
    Status ReadSchedule(u8, ScheduleParams& schedule) const noexcept override
    {
        schedule = running_;
        return Status::Ok();
    }
    Status SetStreamFilter(const StreamFilter&) noexcept override { return Status::Ok(); }
    Status GetStreamDrops(u16, u64& drops) const noexcept override
    {
        drops = 0U;
        return Status::Ok();
    }
    Status RegisterFrerStream(const FrerStreamEntry&) noexcept override { return Status::Ok(); }
    Status DeregisterFrerStream(u16) noexcept override { return Status::Ok(); }
    Status GetFrerCounters(u16, FrerCounters&) const noexcept override { return Status::Ok(); }
    Status ConfigureMacsec(const MacsecChannelConfig&) noexcept override { return Status::Ok(); }
    Status RotateMacsecKey(u8, const MacsecKey&) noexcept override { return Status::Ok(); }
    Status GetMacsecAuthFailures(u8, u64& failures) const noexcept override
    {
        failures = 0U;
        return Status::Ok();
    }

private:
    u64            clockNs_ { 1700000000ULL * kNsPerSecond };
    ScheduleParams running_ {};
    ScheduleParams next_ {};
    bool           pending_ { false };
};

const char* NameOf(OrchestratorState state)
{
    static const char* const kNames[] = { "uninitialised", "ready",    "synchronising", "arming",
                                          "running",       "degraded", "safe state",    "fault" };
    return kNames[static_cast<std::size_t>(state)];
}

/// 1 ms cycle at 1 Gbit/s: 30 us for the safety class alone, 100 us for the class 5, the rest
/// for the classes 0 to 4.
void FillSchedule(PortConfig& port)
{
    port.port                 = 0U;
    port.linkMbps             = 1000U;
    port.traffic[7U]          = TrafficEnvelope { 128U, 256U, 2048U, 1050000ULL };
    port.traffic[5U]          = TrafficEnvelope { 1542U, 3084U, 20000U, 2000000ULL };
    port.schedule.cycleTimeNs = kMs;
    port.schedule.entryCount  = 3U;
    port.schedule.gcl[0U]     = GclEntry { kSafetyOnly, 30000U };
    port.schedule.gcl[1U]     = GclEntry { 0x20U, 100000U };
    port.schedule.gcl[2U]     = GclEntry { 0x1FU, 870000U };
}

void FillConfig(OrchestratorConfig& config)
{
    config.ptp.isGrandmaster = true;
    config.portCount         = 1U;
    FillSchedule(config.ports[0U]);

    config.streamCount       = 1U;
    FrerStreamEntry& stream  = config.streams[0U];
    stream.handle            = 1U;
    stream.vlanId            = 100U;
    stream.paths             = 2U;
    stream.historyLength     = 32U;
    stream.resetTimeoutNs    = 100000000U;
    stream.pathTimeoutNs     = 20000000U;
    stream.testPeriodNs      = 50000000U;
    stream.maxMissingCopies  = 2U;
    stream.minFramesPerTest  = 40U;

    config.startTimeoutNs    = 5U * kNsPerSecond;
    config.activationLeadNs  = 2U * kMs;
    config.checkPeriodNs     = 10U * kMs;
    config.maxTickGapNs      = 5U * kMs;
    config.recoveryTimeNs    = 500U * kMs;
    config.confirmCount      = 3U;
}

class Demo
{
public:
    int Run()
    {
        FillConfig(config_);
        if (backbone_.Init(config_, now_).IsError() || backbone_.Start(now_).IsError())
        {
            std::puts("the configuration was rejected");
            return 1;
        }
        DelayBounds bounds {};
        if (backbone_.Gates().GetBounds(0U, bounds).IsOk())
        {
            std::printf("largest delay at the port: class 7 %.1f us, class 5 %.1f us\n",
                        static_cast<double>(bounds[7U]) / 1000.0,
                        static_cast<double>(bounds[5U]) / 1000.0);
        }
        Step("start-up", 100U, 2U);
        Step("one path fails", 200U, 1U);
        Step("the path returns", 700U, 2U);
        switch_.Corrupt();
        Step("the switch loses its schedule", 100U, 2U);
        PrintLog();
        return (backbone_.State() == OrchestratorState::kSafeState) ? 0 : 1;
    }

private:
    /// One call per millisecond, one frame of the stream per path.
    void Step(const char* what, u32 milliseconds, u8 paths)
    {
        u32 passed = 0U;
        for (u32 i = 0U; i < milliseconds; ++i)
        {
            now_ += kMs;
            switch_.Advance(kMs);
            for (u8 path = 0U; path < paths; ++path)
            {
                bool pass = false;
                if (backbone_.OnFrame(1U, sequence_, path, now_, pass).IsOk() && pass)
                {
                    ++passed;
                }
            }
            ++sequence_;
            const Status status = backbone_.Tick(now_);
            if (status.IsError() && (!reported_))
            {
                reported_ = true;
                std::printf("  reason of the safe state: %u\n", static_cast<unsigned>(status.Error()));
            }
        }
        std::printf("%-30s %4u ms, %4u frames handed on, state: %s\n", what, milliseconds, passed,
                    NameOf(backbone_.State()));
    }

    void PrintLog() const
    {
        std::puts("log:");
        LogEntry entry {};
        for (std::size_t i = 0U; backbone_.GetLogEntry(i, entry).IsOk(); ++i)
        {
            std::printf("  %5llu ms  %-13s -> %-13s reason %u, findings 0x%02x\n",
                        static_cast<unsigned long long>(entry.timeNs / kMs), NameOf(entry.from),
                        NameOf(entry.to), static_cast<unsigned>(entry.reason),
                        static_cast<unsigned>(entry.findings));
        }
    }

    SimulatedSwitch    switch_ {};
    TsnOrchestrator    backbone_ { switch_ };
    OrchestratorConfig config_ {};
    u64                now_ { 0U };
    u16                sequence_ { 0U };
    bool               reported_ { false };
};

} // namespace

int main()
{
    // The object holds all tables. It is too large for the stack of a small target.
    return std::make_unique<Demo>()->Run();
}
