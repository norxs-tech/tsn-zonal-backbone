# TSN Zonal Backbone

Configuration and supervision of a TSN switch in a zonal vehicle network: delay bounds, clock,
redundant paths and safe state.
A reference implementation by [norxs Technology LLC](https://www.norxs.com/).

[![CI](https://github.com/norxs-tech/tsn-zonal-backbone/actions/workflows/ci.yml/badge.svg)](https://github.com/norxs-tech/tsn-zonal-backbone/actions/workflows/ci.yml)
[![CodeQL](https://github.com/norxs-tech/tsn-zonal-backbone/actions/workflows/codeql.yml/badge.svg)](https://github.com/norxs-tech/tsn-zonal-backbone/actions/workflows/codeql.yml)

| | |
|---|---|
| **Version** | 2.0.0 · [Releases](https://github.com/norxs-tech/tsn-zonal-backbone/releases) · [Changes](CHANGELOG.md) |
| **Language** | C++14, AUTOSAR C++14 guidelines |
| **Target** | NXP i.MX 8X, Cortex-A35 |
| **Standards** | IEEE 802.1Q, 802.1AS, 802.1CB, 802.1AE |
| **Compliance** | [ISO/IEC 5230 and ISO/IEC 18974](docs/compliance/openchain.md) · [NIST CSF 2.0](docs/compliance/nist-csf-mapping.md) |
| **Bill of materials** | [SPDX 2.3](sbom/tsn-zonal-backbone.spdx.json) |
| **License** | [norxs Reference Implementation License v1.0](LICENSE) |

---

## What This Is

A C++14 reference implementation of the software beside a Time-Sensitive Networking (TSN)
switch in a zonal gateway. Braking requests, camera streams and diagnostics share one link
there. The switch moves the frames; this library decides whether a configuration is good
enough for it, brings it into operation and watches that it stays in force.

| Question | Answer of the library |
|----------|-----------------------|
| Do the safety frames arrive in time? | An upper bound for the delay at each port, for every traffic class, calculated from the gate schedule and the declared traffic. A schedule that misses a deadline is refused before the switch is touched |
| Do all switches work with the same time? | A clock that follows a fixed grandmaster, ignores implausible measurements and knows its own uncertainty |
| Is the second path still alive? | Removal of redundant copies and supervision of every path, so that the loss of a path is noticed while the other one still works |
| Does the switch do what it was told? | The running schedule and the error counters are read back periodically |
| What happens if one of the answers is no? | Two reactions: full service with a report, or the safe state, in which only the safety class passes |

It shows how we build this kind of software. It is not a production release; what an
integrator has to add is listed under [Status and Limitations](#status-and-limitations).

---

## System Architecture

```
   gPTP stack            network driver             configuration
   Sync, Pdelay          received copies            of the vehicle
        │                       │                         │
┌───────▼───────────────────────▼─────────────────────────▼────────────┐
│                          TsnOrchestrator                             │
│         start-up · supervision · recovery · safe state · log         │
├───────────────────┬─────────────────────────┬────────────────────────┤
│ PtpClockManager   │ GateControlManager      │ FrerManager            │
│ servo, holdover,  │ checks, delay bounds,   │ sequence recovery,     │
│ plausibility      │ change, read-back       │ supervision of paths   │
├───────────────────┴─────────────────────────┴────────────────────────┤
│ SwitchHal: interface to the switch, implemented by the integrator    │
│ clock · schedules · filters · redundant streams · MACsec · counters  │
└──────────────────────────────────┬───────────────────────────────────┘
                                   │
                             TSN switch, PHYs
```

---

## Module Inventory

| Module | Purpose |
|--------|---------|
| **TsnTypes** | Types, limits and error codes. All tables have their size at compile time |
| **SwitchHal** | Interface to the switch. The repository contains no driver for a device |
| **GateControlManager** | Gate schedules (scheduled traffic of IEEE 802.1Q): structure, exclusive window for the safety class, deadlines; start in a future cycle; comparison with the schedule in the switch |
| **DelayAnalysis** | The delay bounds. The model includes waiting for the gate, one blocking frame of a lower class, the unusable end of a window and all higher classes |
| **PtpClockManager** | Clock servo for IEEE 802.1AS messages, measurement of the path delay, limits for every value from the network, holdover with a budget for the uncertainty |
| **FrerManager** | Vector recovery algorithm of IEEE 802.1CB with 16-bit sequence numbers, test for missing copies, timeout per path |
| **TsnOrchestrator** | States of the backbone, checks of the switch, MACsec channels and stream filters, log of the last 64 transitions |

---

## Delay Bounds

For the schedule of the example, with a cycle of 1 ms on a link of 1 Gbit/s:

| Class | Window per cycle | Declared traffic | Bound |
|-------|------------------|------------------|-------|
| 7, safety | 30 µs, alone | 256 bytes at once, 2 Mbit/s | 973.1 µs |
| 5, video | 100 µs | 3,084 bytes at once, 20 Mbit/s | 937.0 µs |

The bound of the class 7 consists of the 970 µs until its next window, 1.0 µs for a frame
that does not fit into the end of the last one, and 2.0 µs for the frames themselves. The
method is in [docs/architecture.md](docs/architecture.md#4-delay-bounds).

A test compares the bounds with a simulation of the transmission rules. It draws 3,000
random schedules with random traffic at the permitted limit. In 6,323 comparisons no
simulated frame is later than its bound, and the closest one reaches it.

---

## States

```
Init()        Start()           clock usable      schedules run
 ──► kReady ──────► kSynchronising ──────► kArming ──────► kRunning ◄─────┐
                          │                   │             │    ▲        │
                          │ timeout           │ timeout     ▼    │ no     │
                          │                   │         kDegraded┘ finding│
                          ▼                   ▼             │             │
                      ┌─────────── kSafeState ◄─────────────┘        Init() + Start()
                      │   only the safety class passes ───────────────────┘
                      ▼
                   kFault    the switch does not accept the safe schedule
```

| Finding | Reaction |
|---------|----------|
| A path or its copies are missing, the clock runs without its source, MACsec or a filter rejects frames, a check of the switch failed once, a call came too late | `kDegraded`: full service, the finding is reported. Back to `kRunning` when no finding has occurred for the recovery time |
| The uncertainty of the clock is above its budget, the switch runs a wrong schedule, or its checks fail several times in a row | `kSafeState`: every port gets a schedule that opens the gate of the safety class only, without a dependence on the network time |
| A port does not accept the safe schedule | `kFault`: the integration must bring the vehicle function into its safe state by other means |

Rejected frames alone never lead to the safe state. Otherwise an attacker could switch off
all other traffic with a few forged frames.

---

## Verification

| Check | Result |
|-------|--------|
| Unit tests (GoogleTest, ASan and UBSan, GCC and Clang) | **100 of 100 passed** |
| Coverage | **99.9 % lines / 100 % functions / 98.1 % branches** (gcovr) |
| Mutation check: deliberate errors in the four modules | 145 of 145 found by the tests |
| Delay bounds against a simulated port | 6,323 comparisons, no frame later than its bound |
| Clock in a closed loop with a simulated oscillator | the deviation never exceeds the stated uncertainty |
| Random faults of the switch | 3,000 operations, every one ends in the state described above |
| cppcheck (`--enable=all`), clang-tidy, CodeQL | 0 findings |
| Cortex-A35 build | largest stack frame 176 bytes, limit 512 bytes; no reference to the heap |
| Pattern scan: exceptions, heap allocation, dynamic containers | 0 occurrences |

All tests run against a simulated switch. Nothing has been measured on hardware, and the
repository gives no execution times or accuracies for a target.

---

## Status and Limitations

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
- Coverage is measured as line, function and branch coverage. MC/DC has not been measured.
  There is no safety case and no certification for this code.

---

## Build Instructions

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

---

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

---

## Repository Structure

```
tsn-zonal-backbone/
├── include/norxs/tsn/ · src/   Modules of the table above
├── tests/                      100 test cases in 4 files, simulated switch
├── examples/                   Example for the host
├── docs/
│   ├── architecture.md         Methods, states, timing, memory, integration
│   ├── safety_concept.md       Faults, their detection and the reactions
│   └── compliance/             ISO/IEC 5230, ISO/IEC 18974, NIST CSF 2.0
├── cmake/                      Toolchain file for the i.MX 8X
├── sbom/                       SPDX 2.3 bill of materials
├── tools/generate_sbom.py      Writes and checks the bill of materials
├── .github/                    CI, CodeQL, release, Dependabot, template
├── CHANGELOG.md · CONTRIBUTING.md · SECURITY.md · NOTICE · LICENSE
```

---

## Security

Please report vulnerabilities in private, see [SECURITY.md](SECURITY.md). The library has no
third-party dependency besides the C++ standard library; GoogleTest is used by the tests
only.

---

## Support

| Subject | Way |
|---------|-----|
| Question, defect, proposal | [Issues](https://github.com/norxs-tech/tsn-zonal-backbone/issues) |
| Vulnerability | In private to security@norxs.com, see [SECURITY.md](SECURITY.md) |
| License, integration, work products | contact@norxs.com |

[CONTRIBUTING.md](CONTRIBUTING.md) describes the rules for changes.

---

## License and Commercial Use

This reference implementation is published under the
[norxs Reference Implementation License v1.0](LICENSE). Commercial use requires a separate license
agreement, see [licensing](https://www.norxs.com/licensing).

norxs Technology LLC offers:

- Source rights for use in products
- Drivers for TSN switches and connection to the gPTP stack of the platform
- Schedules and end-to-end delay analysis for a vehicle network
- ISO 26262 safety work products (FMEA, FTA, DFA)
- UN R155 / ISO/SAE 21434 cybersecurity work products
- Long-term engineering support and maintenance

**Contact:** [www.norxs.com](https://www.norxs.com/) · contact@norxs.com

---

## Standards

IEEE 802.1Q (scheduled traffic, stream filtering and policing) · IEEE 802.1AS · IEEE 802.1CB · IEEE 802.1AE · AUTOSAR C++14 · SPDX 2.3

---

*(c) 2026 norxs Technology LLC. All rights reserved.*
