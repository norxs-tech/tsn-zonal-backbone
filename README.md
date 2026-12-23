# TSN Zonal Backbone

Configuration and supervision of a TSN switch in a zonal vehicle network: delay bounds, clock,
redundant paths and safe state.
A reference implementation by [norxs Technology LLC](https://www.norxs.com/).

[![CI](https://github.com/norxs-tech/tsn-zonal-backbone/actions/workflows/ci.yml/badge.svg)](https://github.com/norxs-tech/tsn-zonal-backbone/actions/workflows/ci.yml)
[![CodeQL](https://github.com/norxs-tech/tsn-zonal-backbone/actions/workflows/codeql.yml/badge.svg)](https://github.com/norxs-tech/tsn-zonal-backbone/actions/workflows/codeql.yml)

| | |
|---|---|
| **Version** | 2.1.0 · [Releases](https://github.com/norxs-tech/tsn-zonal-backbone/releases) · [Changes](CHANGELOG.md) |
| **Language** | C++14, AUTOSAR C++14 guidelines |
| **Target** | NXP i.MX 8X, Cortex-A35 |
| **Standards** | IEEE 802.1Q, 802.1AS, 802.1CB, 802.1AE |
| **Compliance** | [ISO/IEC 5230 and ISO/IEC 18974](docs/compliance/openchain.md) · [NIST CSF 2.0](docs/compliance/nist-csf-mapping.md) |
| **Part of** | [Zonal E/E reference stack](https://www.norxs.com/capability/zonal#tsn-zonal-backbone), www.norxs.com |
| **Bill of materials** | [SPDX 2.3](sbom/tsn-zonal-backbone.spdx.json) |
| **License** | [norxs Reference Implementation License v1.0](LICENSE) |

## Overview

In a zonal gateway, braking requests, camera streams and diagnostics share one link. The
switch for Time-Sensitive Networking (TSN) moves the frames; this library decides whether a configuration is good
enough for it, brings it into operation and watches that it stays in force.

| Question | Answer of the library |
|----------|-----------------------|
| Do the safety frames arrive in time? | An upper bound for the delay at each port, for every traffic class, calculated from the gate schedule and the declared traffic. A schedule that misses a deadline is refused before the switch is touched |
| Do all switches work with the same time? | A clock that follows a fixed grandmaster, ignores implausible measurements and knows its own uncertainty |
| Is the second path still alive? | Removal of redundant copies and supervision of every path, so that the loss of a path is noticed while the other one still works |
| Does the switch do what it was told? | The running schedule and the error counters are read back periodically |
| What happens if one of the answers is no? | Two reactions: full service with a report, or the safe state, in which only the safety class passes |

What an integrator has to add for use in a product is
listed under [Status and limitations](#status-and-limitations).

![Structure of the library: orchestrator, clock, gate schedules, redundant streams and switch interface](docs/img/structure.svg)

## Verification

| Check | Result |
|-------|--------|
| Unit tests (GoogleTest, ASan and UBSan, GCC and Clang) | **106 of 106 passed** |
| Coverage | **100 % lines / 100 % functions / 99.9 % branches** (gcovr) |
| MC/DC | **182 of 182** conditions in decisions with several conditions; of the decisions with one condition, 207 of 208 have been true and false. The [coverage record](docs/coverage_record.md) gives the reason for the other one |
| Mutation check: deliberate errors in the four modules | 145 of 145 found by the tests |
| Delay bounds against a simulated port | 6,323 comparisons, no frame later than its bound |
| Clock in a closed loop with a simulated oscillator | the deviation never exceeds the stated uncertainty |
| Random faults of the switch | 3,000 operations, every one ends in the state described above |
| cppcheck (`--enable=all`), clang-tidy, CodeQL | 0 findings |
| Cortex-A35 build | largest stack frame 176 bytes, limit 512 bytes; no reference to the heap |
| Pattern scan: exceptions, heap allocation, dynamic containers | 0 occurrences |

All tests run against a simulated switch. Nothing has been measured on hardware, and the
repository gives no execution times or accuracies for a target.

## Delay bounds

For the schedule of the example, with a cycle of 1 ms on a link of 1 Gbit/s:

| Class | Window per cycle | Declared traffic | Bound |
|-------|------------------|------------------|-------|
| 7, safety | 30 µs, alone | 256 bytes at once, 2 Mbit/s | 973.1 µs |
| 5, video | 100 µs | 3,084 bytes at once, 20 Mbit/s | 937.0 µs |

The bound of the class 7 consists of the 970 µs until its next window, 1.0 µs for a frame
that does not fit into the end of the last one, and 2.0 µs for the frames themselves. The
method is in [docs/architecture.md](docs/architecture.md#4-delay-bounds).

A test compares the bounds with a simulation of the transmission rules. It draws 3,000
random schedules with random traffic at the permitted limit.

![Histogram of 6,323 comparisons between simulated delay and calculated bound](docs/img/delay-bounds.svg)

## Clock

When the time source is lost, the clock keeps its learnt rate and states its own uncertainty.
The time counts as valid until the uncertainty reaches the budget of the configuration.

![Deviation of the clock and stated uncertainty after the loss of the time source](docs/img/holdover.svg)

The test `readme_figures` repeats both evaluations and compares them with the figures, on every
push in CI as well.

## States

```mermaid
stateDiagram-v2
    [*] --> kReady: Init()
    kReady --> kSynchronising: Start()
    kSynchronising --> kArming: clock usable
    kArming --> kRunning: schedules run
    kRunning --> kDegraded: finding
    kDegraded --> kRunning: no finding for the recovery time
    kSynchronising --> kSafeState: timeout
    kArming --> kSafeState: timeout
    kRunning --> kSafeState
    kDegraded --> kSafeState
    kSafeState --> kReady: Init()
    kSafeState --> kFault: safe schedule not accepted
```

| Finding | Reaction |
|---------|----------|
| A path or its copies are missing, the clock runs without its source, MACsec or a filter rejects frames, a check of the switch failed once, a call came too late | `kDegraded`: full service, the finding is reported. Back to `kRunning` when no finding has occurred for the recovery time |
| The uncertainty of the clock is above its budget, the switch runs a wrong schedule, or its checks fail several times in a row | `kSafeState`: every port gets a schedule that opens the gate of the safety class only, without a dependence on the network time |
| A port does not accept the safe schedule | `kFault`: the integration must bring the vehicle function into its safe state by other means |

Rejected frames alone never lead to the safe state. Otherwise an attacker could switch off
all other traffic with a few forged frames.

## Modules

| Module | Purpose |
|--------|---------|
| **TsnTypes** | Types, limits and error codes. All tables have their size at compile time |
| **SwitchHal** | Interface to the switch. The repository contains no driver for a device |
| **GateControlManager** | Gate schedules (scheduled traffic of IEEE 802.1Q): structure, exclusive window for the safety class, deadlines; start in a future cycle; comparison with the schedule in the switch |
| **DelayAnalysis** | The delay bounds. The model includes waiting for the gate, one blocking frame of a lower class, the unusable end of a window and all higher classes |
| **PtpClockManager** | Clock servo for IEEE 802.1AS messages, measurement of the path delay, limits for every value from the network, holdover with a budget for the uncertainty |
| **FrerManager** | Vector recovery algorithm of IEEE 802.1CB with 16-bit sequence numbers, test for missing copies, timeout per path |
| **TsnOrchestrator** | States of the backbone, checks of the switch, MACsec channels and stream filters, log of the last 64 transitions |

## Status and limitations

- **No driver.** The implementation of `SwitchHal` for a switch such as the NXP SJA1110 or
  the Marvell 88Q5050 is part of the integration.
- **Bounds hold for one port.** The end-to-end delay is the sum over the ports of the path
  plus the delays of links and switches. The traffic at a later port has a larger burst; its
  envelope has to say so.
- **Bounds rely on the declared traffic.** Stream filters enforce it in the switch. Frame
  preemption (IEEE 802.1Qbu) and the credit-based shaper are not modelled.
- **During a change of the schedule** at run time, the bounds hold from the first complete
  cycle of the new schedule.
- **gPTP messages** are received, sent and time-stamped by the stack of the platform. The
  library takes the values. The grandmaster is fixed; there is no best master algorithm and
  no second time domain.
- **The uncertainty** assumes that errors of the measurement, among them different delays of
  the two directions, are part of the lock threshold.
- **A forged time source** can move the clock within the stated uncertainty. Protection
  against that needs MACsec on the links.
- **MACsec** channels are set up and supervised here. Key agreement (IEEE 802.1X MKA) and
  the storage of keys belong to the platform.
- **Sporadic streams.** Without a minimum number of frames, a loss is noticed only with the
  next frame.
- Coverage and MC/DC are measured on the host with tools that are not qualified.
  There is no safety case and no certification for this code.

## Build and test

Requirements: CMake 3.20 or later, a C++14 compiler (CI uses GCC 13 and Clang 18),
GoogleTest for the tests.

```bash
cmake -B build -G Ninja -DNORXS_BUILD_TESTS=ON -DNORXS_ENABLE_SANITIZERS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

| Option | Purpose |
|--------|---------|
| `NORXS_BUILD_TESTS` | Unit tests |
| `NORXS_BUILD_EXAMPLES` | `zonal-gateway-demo` |
| `NORXS_ENABLE_SANITIZERS` | AddressSanitizer and UndefinedBehaviorSanitizer |
| `NORXS_ENABLE_COVERAGE` | Instrumentation for gcov |
| `NORXS_STRICT_WARNINGS` | Treat warnings as errors (default ON) |

Cross-compilation for the NXP i.MX 8X (Cortex-A35):

```bash
cmake -B build-imx8x -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE=cmake/Toolchain-aarch64-imx8x.cmake
cmake --build build-imx8x
```

## Example

`zonal-gateway-demo` runs on the host with a simulated switch:

```
largest delay at the port: class 7 973.1 us, class 5 937.0 us
start-up                        100 ms,  100 frames handed on, state: running
one path fails                  200 ms,  200 frames handed on, state: degraded
the path returns                700 ms,  700 frames handed on, state: running
  reason of the safe state: 109
the switch loses its schedule   100 ms,  100 frames handed on, state: safe state
```

Use in a gateway:

```cpp
MySwitch        device;               // implements norxs::tsn::SwitchHal
TsnOrchestrator backbone{device};

if (backbone.Init(config, MonotonicNs()).IsError()) { /* the configuration is refused */ }
if (backbone.Start(MonotonicNs()).IsError())        { /* not ready */ }

// Periodic task
const Status status = backbone.Tick(MonotonicNs());
if (backbone.State() == OrchestratorState::kFault)  { /* bring the vehicle function into its safe state */ }

// For every received copy of a redundant stream
bool pass = false;
if (backbone.OnFrame(handle, sequenceNumber, path, MonotonicNs(), pass).IsOk() && pass) { /* hand on */ }
```

## Documentation

| Document | Content |
|---|---|
| [Architecture](docs/architecture.md) | Methods, derivation of the bounds, states, timing, memory, integration |
| [Safety concept](docs/safety_concept.md) | Faults, their detection and the reactions |
| [Coverage record](docs/coverage_record.md) | MC/DC, open decision and its reason |
| [ISO/IEC 5230, ISO/IEC 18974](docs/compliance/openchain.md) | License compliance and security assurance |
| [NIST CSF 2.0](docs/compliance/nist-csf-mapping.md) | Mapping to the framework |
| [Changelog](CHANGELOG.md) | Changes of every version |

## Releases

Every release is built by GitHub Actions from a tagged commit whose checks have passed. It
contains the source archive, the bill of materials, SHA-256 checksums and a signed attestation
of its origin. To check a download:

```bash
sha256sum --check SHA256SUMS
gh attestation verify tsn-zonal-backbone-2.1.0.tar.gz --repo norxs-tech/tsn-zonal-backbone
```

## Support and security

| Subject | Contact |
|---|---|
| Question, defect, proposal | [Issues](https://github.com/norxs-tech/tsn-zonal-backbone/issues) |
| Vulnerability | security@norxs.com, in private. See [SECURITY.md](SECURITY.md) |
| License, integration, work products | contact@norxs.com |

[CONTRIBUTING.md](CONTRIBUTING.md) describes the rules for changes.

## License

[norxs Reference Implementation License v1.0](LICENSE). The source can be read and evaluated;
use in a product requires a [commercial license](https://www.norxs.com/licensing).

norxs supplies the license together with the work that a vehicle programme needs:
drivers for TSN switches, connection to the gPTP stack, schedules and end-to-end delay analysis
for a vehicle network, ISO 26262 and ISO/SAE 21434 work products, integration and maintenance.

(c) 2026 norxs Technology LLC
