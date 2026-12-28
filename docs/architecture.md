# Architecture: norxs tsn-zonal-backbone

**Revision:** 2.2.4
**Date:** 2026-12-28
**(c) 2026 norxs Technology LLC. All rights reserved.**

## 1. Principles

- **Check first.** A configuration is evaluated completely before the first access to the
  switch. A refused configuration changes nothing, also not in the safe state.
- **Fixed memory.** All tables have their size at compile time. There is no heap allocation,
  no exception and no recursion.
- **Integers only.** Times are nanoseconds in 64 bits, rates are parts per million or billion.
  Upper bounds of the delay are rounded up, capacities down.
- **One task.** All functions are called from one task and take the time of a monotonic clock
  as an argument. The clock of the network is adjusted and therefore serves only for the start
  of schedules, never for timeouts.
- **Errors do not get lost.** Every function that can fail returns a `Status`, and the
  compiler reports a caller that ignores it.

## 2. Dependencies

```
TsnOrchestrator
 ├── PtpClockManager ────────────┐
 ├── GateControlManager          │
 │    └── DelayAnalysis          ├── SwitchHal ── TsnTypes
 └── FrerManager                 │
      └── SequenceRecovery ──────┘
```

`GateControlManager`, `PtpClockManager`, `FrerManager` and `SequenceRecovery` can be used on
their own.

## 3. Schedules

A schedule is a list of up to 256 entries. Each entry has a gate mask, one bit per traffic
class, and a duration. The list repeats with the cycle.

`GateControlManager::Validate()` checks in this order:

1. port, link speed and declared traffic
2. number of entries, cycle time between 100 µs and 1 s, valid base time, no entry of zero
   length, sum of the entries equal to the cycle
3. a window in which only the class 7 is open, long enough for its longest frame
4. the delay bound of every class that has a deadline

`Activate()` reads the clock of the switch and looks for the first start of a cycle after a
configured lead, with the phase of the base time. The switch therefore never gets a start in
the past. All switches with the same base time run in phase.

After the change, and then periodically, `Verify()` reads the list from the switch. Gate
masks, durations, cycle and phase have to match.

## 4. Delay Bounds

### Model of a port

The model follows the rules for scheduled traffic with strict priority:

- A frame starts only if it ends before the gate of its class closes.
- Among the classes with an open gate, the one with the highest number goes first.
- A frame on the link is not interrupted.

The traffic of a class is limited by an envelope: at most `burstBytes + rate * t` in every
interval of the length `t`, with frames of at most `maxFrameBytes`. Sizes are sizes on the
link; a frame with VLAN tag, preamble and interframe gap has up to 1,542 bytes.

### Symbols

| Symbol | Meaning |
|--------|---------|
| `b`, `r`, `F` | Burst, rate and longest frame of the class, as link time and share of the link |
| `window k` | Longest time without interruption in which the gate is open, across entries and across the end of the cycle; `len_k` is its length, `gap_k` the time until the next one |
| `B_k` | Longest frame of a lower class whose gate is open in the window `k` |
| `H(t)` | Traffic of the higher classes that share a window: the sum of `b_h + r_h * (D_h + t)`. What is sent during `t` has arrived in this time or at most the delay `D_h` before |
| `T` | Cycle time |

The classes are calculated from 7 to 0, because `H` needs the bounds of the higher classes.
A class without a declared burst has no bound, and neither has a lower class that shares a
window with it.

### Why the end of a window is lost

A frame that arrives at the end of a window can wait for a blocking frame `B_k` and then find
that the rest of the window is shorter than the frame. The last `B_k + F` of a window are
therefore not usable, `d_k = min(len_k, B_k + F)`. An arrival before that point is served
earlier, by at least the time that it comes earlier.

### Case 1: every window holds the traffic since the last one

For each window `k` and its successor `n`, with the interval `X = len_k + gap_k + len_n`:

```
condition   B_n + b + H(X) + r * X  <=  len_n
bound       max over k of   d_k + gap_k + B_n + b + H(X)
```

### Case 2: the traffic needs several windows

The windows guarantee a rate after a latency. With the usable length
`u_k = max(0, len_k - B_k - F)`:

```
R = sum of u_k / T
L = max over all pairs of windows of   (time from d_k to the start of a later window)
                                      - (length served in between) / R
bound = (b + H_0 + R * L) / (R - r_H)
```

`H_0` is the part of `H` that does not depend on `t`, and `r_H` the sum of the rates of the
higher classes. The bound exists only if `r + r_H < R`. For a gate that is always open, `R` is
1 and `L` is `B`.

The result is the smaller of the two cases. Bounds above one second count as none.

### Change of the schedule

These bounds hold for a port that keeps its schedule and whose queues have been empty once. When
another schedule starts during operation, frames can be waiting. They have arrived at most the old
bound `D_old` before the change. In the time `t` after it, the class therefore has at most
`b + r * (D_old + t)` to send. This is the traffic of an envelope with the burst

```
b' = b + r * D_old
```

`DelayAnalysis::Compute()` with the new schedule and these bursts gives the bounds at the change.
For a frame that arrived before the change, the bound counts from the change. A class without an
old bound has none at the change, because the amount that waits is unknown. The bounds at the
change apply until the queues have been empty once again.

The rules of the model hold across the change as well: a frame starts only if its gate stays open
until its end, also when the new schedule closes it.

### Verification

Exact values for hand-calculated schedules, and a comparison with an event simulation of the
port (`DelayBoundsProperty` in `tests/test_GateControlManager.cpp`): random gates, link speeds
and envelopes; each sender uses its envelope fully; classes without an envelope always have a
frame of the longest size waiting. A second comparison starts another random schedule at a random
time of the cycle.

## 5. Clock

### Measurements

The path delay comes from the four times of a peer delay measurement. Each new value enters
with a weight of an eighth. The deviation from the grandmaster is

```
x = received - origin - correction - path delay
```

A measurement is rejected if a time is malformed, the source is not the configured one, the
sequence number is repeated, the path delay is unknown or implausible, or the correction is
above one second.

### Servo

Each measurement corrects half of the deviation until the next one. An eighth of it goes into
the learned rate `I`, which takes over the error of the oscillator. With the interval `T`
between two measurements and the rate error `d` of the oscillator:

```
I(k)   = I(k-1) + x(k) / (8 T)
x(k+1) = x(k) + T * (d - I(k)) - x(k) / 2
```

The characteristic polynomial is `z² - 11/8 z + 1/2`. Its roots have the magnitude
`sqrt(1/2)`, so that a deviation halves with every two measurements.

Before the clock is locked, a deviation above `stepThresholdNs` is corrected in one step.
After that there are no steps, because the schedules rely on the clock.

### Uncertainty

While the clock is usable, its deviation is at most

```
U(t) = lockThreshold + holdoverDrift * (time since the last good measurement)
```

A good measurement is one within the lock threshold `L`, when the one before was good as well.
This is why the bound holds: for two good measurements in a row, the second equation gives

```
T * (d - I(k))   = x(k+1) - x(k) / 2
T * (d - I(k+1)) = 7/8 x(k+1) - x(k) / 2      magnitude at most 11/8 L
```

The learned rate is therefore wrong by at most `11/8 * L / T`. After a loss of the
measurements, the correction for one interval stays active until the timeout of at most four
intervals; `|x * (1 - n/2)|` is at most `L` for these. `Check()` refuses a configuration
whose `holdoverDriftPpb` is below `11/8 * L / T`. The change of the oscillator during the
holdover, mainly by the temperature, has to be added to that value.

A measurement outside `U` cannot be right as long as the source is right. It is rejected and
does not move the clock. If such values continue, `U` reaches `holdoverBudgetNs`, and the time
is not usable any more. The library does not decide who is wrong.

## 6. Redundant Streams

`SequenceRecovery` implements the vector recovery algorithm of IEEE 802.1CB. It remembers the
latest number and which of the numbers before it have been handed on, up to 64. Distances are
calculated modulo 65,536.

| Number of the frame | Result |
|---------------------|--------|
| ahead by less than the history length | handed on, the window moves |
| inside the history, not yet seen | handed on, out of order |
| inside the history, seen | discarded as a copy |
| anything else | discarded as rogue. The window does not move |

When no frame has been accepted for `resetTimeoutNs`, the next number starts a new sequence, so
that a restarted sender is accepted again.

Three checks supervise the redundancy:

- **Copies.** In every test period, each frame that was handed on must have one copy less than
  there are paths. The difference may be up to `maxMissingCopies`; frames that are on the way
  at the border of a period need this tolerance. It has to be smaller than the number of frames
  that a path delivers in a period. Otherwise the loss of a path stays within it.
- **Paths.** A path without a frame for `pathTimeoutNs` is silent. Frames with rogue numbers
  do not count.
- **Stream.** Fewer frames than `minFramesPerTest` in a period.

The switch can remove the copies itself (`recoveryInSwitch`). The first and the third check
then use its counters.

## 7. Orchestrator

### Checks during operation

| Check | Interval |
|-------|----------|
| State of the clock, silent paths, time since the last call | every call of `Tick()` |
| Copies of a stream | test period of the stream |
| Schedule of one port, all counters of MACsec and of the filters | `checkPeriodNs`, the ports take turns |

A failed check of a port is repeated for the same port in the next period. After
`confirmCount` periods in a row with a failure, the safe state follows.

### Time until the safe state

```
wrong schedule      at most (number of ports + confirmCount) * checkPeriodNs
failing switch      at most confirmCount * checkPeriodNs
lost time source    when the uncertainty reaches the budget:
                    (holdoverBudgetNs - lockThresholdNs) / holdoverDriftPpb
```

`activationLeadNs` until the start of the safe schedule and one period of `Tick()` come on top
of each. With two ports, three confirmations and 10 ms per check, a wrong schedule is noticed
after 50 ms at most.

### Safe state

Every port gets a schedule of one entry in which only the gate of the class 7 is open. It has
no phase that has to match other switches. A port that fails does not keep the others from
getting it. The schedule is checked further, and it is applied again after a deviation.
`confirmCount + 1` failed attempts in a row lead to `kFault`.

Only `Init()` leaves the safe state and `kFault`. It resets the switch, and MACsec channels have to
be added again.

### Log

64 entries with time, both states, reason and findings. Only transitions are recorded. Since
`kDegraded` lasts at least `recoveryTimeNs`, a continuing attack does not displace older
entries.

## 8. Memory

| Item | Size |
|------|------|
| `TsnOrchestrator` with all tables, AArch64 | 58,104 bytes |
| `OrchestratorConfig`, needed during `Init()` only | 42,488 bytes |
| Code of the library, Cortex-A35, GCC 13.3, `-O3` | 26,572 bytes |
| Largest stack frame | 192 bytes |

## 9. Integration

1. Implement `SwitchHal` for the device. A value that could not be read is an error, never a
   default. `ReadClock()` returns seconds and nanoseconds of the same instant. `ApplySchedule()`
   leaves the running schedule in force until the start time. `Init()` leaves frame preemption and
   the credit-based shaper off, because the delay bounds assume it.
2. Bring the switch in `Init()` into a state in which the ports pass no traffic that the safe
   state would not pass, if the vehicle needs that before the start.
3. Declare the traffic of every class that shares a window with a class that has a deadline.
   Set stream filters so that no sender exceeds it.
4. Choose the lock threshold from the accuracy of the time stamps and the asymmetry of the
   links, and `holdoverDriftPpb` from the data sheet of the oscillator and the bound in
   section 5.
5. Add the bounds of all ports on a path, the delays of links and switches, and the
   uncertainty of the clocks, and compare the sum with the requirement of the vehicle function.
   Before a schedule is changed during operation, do the same with the bounds at the change.
6. Call `Tick()` at least once per `maxTickGapNs`, from a task that a watchdog supervises.
7. React to `kFault`, and decide which functions of the vehicle need a warning in `kDegraded`.

(c) 2026 norxs Technology LLC
