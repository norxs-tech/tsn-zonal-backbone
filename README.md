# TSN Zonal Backbone

Configuration and supervision of a TSN switch in a zonal vehicle network: delay bounds, clock,
redundant paths and safe state.
A reference implementation by [norxs Technology LLC](https://www.norxs.com/).

[![CI](https://github.com/norxs-tech/tsn-zonal-backbone/actions/workflows/ci.yml/badge.svg)](https://github.com/norxs-tech/tsn-zonal-backbone/actions/workflows/ci.yml)
[![CodeQL](https://github.com/norxs-tech/tsn-zonal-backbone/actions/workflows/codeql.yml/badge.svg)](https://github.com/norxs-tech/tsn-zonal-backbone/actions/workflows/codeql.yml)

| | |
|---|---|
| **Version** | 2.2.4 · [Releases](https://github.com/norxs-tech/tsn-zonal-backbone/releases) · [Changes](CHANGELOG.md) |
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

The tasks of the integrator are listed under [Status and limitations](#status-and-limitations).

![Structure of the library: orchestrator, clock, gate schedules, redundant streams and switch interface](docs/img/structure.svg)

## Verification

| Check | Result |
|-------|--------|
| Unit tests (GoogleTest, ASan and UBSan, GCC and Clang) | **108 of 108 passed** |
| Coverage | **100 % lines / 100 % functions / 100 % branches** (gcovr) |
| MC/DC | **182 of 182** conditions in decisions with several conditions; all **208** decisions with one condition have been true and false. Method: [coverage record](docs/coverage_record.md) |
| Mutation check: deliberate errors in the four modules | 145 of 145 found by the tests |
| Delay bounds against a simulated port | 6,323 comparisons with one schedule and 2,216 after a change of the schedule, no frame later than its bound |
| Clock in a closed loop with a simulated oscillator | the deviation never exceeds the stated uncertainty |
| Random faults of the switch | 3,000 operations: a wrong schedule is noticed within 50 ms, and the safe state passes only the class 7 |
| cppcheck (`--enable=all`), clang-tidy | 0 findings |
| CodeQL (`security-and-quality`) | no open finding, checked with every push |
| Cortex-A35 build | largest stack frame 192 bytes, limit 512 bytes; no reference to the heap |
| Pattern scan: exceptions, heap allocation, dynamic containers | 0 occurrences |

The automatic tests run against a model of the switch with a clock of its own, so that every fault
can be repeated at any moment. Execution times and the accuracy of the clock depend on the switch
and the controller and are measured during the integration.

### Platforms

The following platforms (OS/CPU combinations) are tested in CI with every change. The tests of a
release run on its source archive, on x86_64 and aarch64. A release lists 109 results: the 108 unit
tests and a check of the figures in this README.

| OS | CPU | Compiler |
|---|---|---|
| Linux | x86_64 | GCC 13 and Clang 18 with ASan and UBSan; GCC 13, optimized |
| Linux | aarch64 | GCC 13, optimized for the Cortex-A35 |

## Delay bounds

For the schedule of the example, with a cycle of 1 ms on a link of 1 Gbit/s:

| Class | Window per cycle | Declared traffic | Bound |
|-------|------------------|------------------|-------|
| 7, safety | 30 µs, alone | 256 bytes at once, 2 Mbit/s | 973.1 µs |
| 5, video | 100 µs | 3,084 bytes at once, 20 Mbit/s | 937.0 µs |

The bound of the class 7 consists of the 970 µs until its next window, 1.02 µs for a frame
that does not fit into the end of the last one, and 2.05 µs for the frames themselves. The
method is in [docs/architecture.md](docs/architecture.md#4-delay-bounds).

A test compares the bounds with a simulation of the transmission rules. It draws 3,000
random schedules with random traffic at the permitted limit. A second test changes the schedule
at a random time.

![Histogram of 6,323 comparisons between simulated delay and calculated bound](docs/img/delay-bounds.svg)

## Clock

When the time source is lost, the clock keeps its learned rate and states its own uncertainty.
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
    kFault --> kReady: Init()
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
| **SwitchHal** | Interface to the switch and its clock. The driver of the device implements it |
| **GateControlManager** | Gate schedules (scheduled traffic of IEEE 802.1Q): structure, exclusive window for the safety class, deadlines; start in a future cycle; comparison with the schedule in the switch |
| **DelayAnalysis** | The delay bounds. The model includes waiting for the gate, one blocking frame of a lower class, the unusable end of a window and all higher classes |
| **PtpClockManager** | Clock servo for IEEE 802.1AS messages, measurement of the path delay, limits for every value from the network, holdover with a budget for the uncertainty |
| **FrerManager** | Vector recovery algorithm of IEEE 802.1CB with 16-bit sequence numbers, test for missing copies, timeout per path |
| **TsnOrchestrator** | States of the backbone, checks of the switch, MACsec channels and stream filters, log of the last 64 transitions |

## Status and limitations

- **Drivers.** The drivers of the switch and of the network controller are part of the
  integration. The first one implements `SwitchHal`, for example for the NXP SJA1110 or the
  Marvell 88Q5050. The second one hands the sequence number and the path of every redundant frame
  to `OnFrame()`, unless the switch removes the copies itself.
- **End-to-end delay.** A bound holds for one port. The integrator adds the bounds of all ports on
  the path and the delays of links and switches. The traffic at a later port has a larger burst; its
  envelope has to say so.
- **Declared traffic.** The bounds rely on it. Stream filters enforce it in the switch. Frame
  preemption (IEEE 802.1Qbu) and the credit-based shaper are outside of the model; the driver
  leaves both switched off.
- **Change of a schedule** during operation. Frames that wait at the change add to the traffic of
  the new schedule. The integrator calculates the bounds for this case as described in the
  [architecture](docs/architecture.md#change-of-the-schedule) and compares them with the deadlines.
- **gPTP messages** are received, sent and time-stamped by the stack of the platform, which hands
  the values to the library. The configuration fixes the grandmaster, and the library follows one
  time domain.
- **The lock threshold** covers the errors of the measurement, among them different delays of the
  two directions. The integrator chooses it from the accuracy of the time stamps and the asymmetry
  of the links.
- **A forged time source** can move the clock within the stated uncertainty. MACsec on the links
  protects against it.
- **MACsec** channels are set up and supervised here. The platform provides the key agreement
  (IEEE 802.1X MKA) and the storage of the keys.
- **Sporadic streams** (`minFramesPerTest` = 0). The loss of a path shows with the frames that
  arrive, as soon as more than `maxMissingCopies` copies are missing in one test period. The
  integrator sets this tolerance below the number of frames that a path delivers in a period.
- The vehicle programme adds the qualification of the tools (ISO 26262-8, clause 11), the safety
  analyses of the vehicle, the safety case and the certification.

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

`zonal-gateway-demo` runs on the host with a model of the switch:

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
| [Coverage record](docs/coverage_record.md) | MC/DC, fault injection, check of the tests |
| [ISO/IEC 5230, ISO/IEC 18974](docs/compliance/openchain.md) | License compliance and security assurance |
| [NIST CSF 2.0](docs/compliance/nist-csf-mapping.md) | Mapping to the framework |
| [Changelog](CHANGELOG.md) | Content of the version |

## Releases

Every release is built by GitHub Actions from a tagged commit whose checks have passed. It
contains the source archive, the bill of materials, the results of the tests, SHA-256 checksums,
and signed attestations of the origin and of the tests. To check a download:

```bash
sha256sum --check SHA256SUMS
gh attestation verify tsn-zonal-backbone-2.2.4.tar.gz --repo norxs-tech/tsn-zonal-backbone
gh attestation verify tsn-zonal-backbone-2.2.4.tar.gz --repo norxs-tech/tsn-zonal-backbone \
  --predicate-type https://in-toto.io/attestation/test-result/v0.1
```

The releases meet [SLSA Build Level 2](https://slsa.dev/spec/v1.2/build-track-basics#build-l2-hosted-build-platform)
through [GitHub artifact attestations](https://docs.github.com/en/actions/concepts/security/artifact-attestations).

## Support and security

| Subject | Contact |
|---|---|
| Question, defect, proposal | [Issues](https://github.com/norxs-tech/tsn-zonal-backbone/issues) |
| Vulnerability | security@norxs.com, in private. See [SECURITY.md](SECURITY.md) |
| License, integration, work products | contact@norxs.com |

[CONTRIBUTING.md](CONTRIBUTING.md) describes the rules for changes.

## License

[norxs Reference Implementation License v1.0](LICENSE). The source can be read, compiled and
run for evaluation; use in a product requires a [commercial license](https://www.norxs.com/licensing).

norxs supplies the license together with the work that a vehicle programme needs:
drivers for TSN switches, connection to the gPTP stack, schedules and end-to-end delay analysis
for a vehicle network, ISO 26262 and ISO/SAE 21434 work products, integration and maintenance.

(c) 2026 norxs Technology LLC
