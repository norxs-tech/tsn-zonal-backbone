# Safety Concept: norxs tsn-zonal-backbone

**Revision:** 2.2.4
**Date:** 2026-12-28
**(c) 2026 norxs Technology LLC. All rights reserved.**

## 1. Scope

The document describes which faults of the backbone the library detects and how it reacts. It
is an input for the safety analysis of a vehicle project, in the sense of an element that is
developed without knowledge of the vehicle (ISO 26262-10, safety element out of context).

The vehicle project assigns the ASIL, which follows from the hazards of the vehicle function. It
adds the evidence for this level, the safety case and the assessment.

## 2. Assumptions

| ID | Assumption |
|----|------------|
| **A-1** | Safety-relevant frames carry end-to-end protection between their sender and receiver, for example AUTOSAR E2E. The receiver detects corruption, delay and loss and reacts by itself |
| **A-2** | Losing all traffic except the class 7 is acceptable for the vehicle in the safe state |
| **A-3** | The switch follows the transmission rules in section 4 of the [architecture](architecture.md) |
| **A-4** | The declared traffic is the real one, or stream filters enforce it |
| **A-5** | A watchdog supervises the task that calls `Tick()` |
| **A-6** | The monotonic clock of the processor is independent of the clock of the switch |
| **A-7** | Before a schedule is changed during operation, the bounds at the change have been compared with the deadlines, see section 4 of the [architecture](architecture.md#change-of-the-schedule) |

## 3. Faults, Detection, Reaction

| ID | Fault | Detection | Reaction |
|----|-------|-----------|----------|
| **F-1** | The configured schedule cannot keep a deadline | Delay bounds in `Init()` and `UpdateSchedule()` | The configuration is refused, the old state remains |
| **F-2** | The switch runs another schedule than configured | Read-back, `confirmCount` times in a row | Safe state |
| **F-3** | A new schedule does not start | Timeout after the start time | Safe state |
| **F-4** | The switch does not answer | Error of the driver, `confirmCount` periods in a row | Safe state |
| **F-5** | The time source is lost | No Sync until the timeout | Report. The clock keeps its rate |
| **F-6** | The time source is lost for too long, or it delivers wrong values | The uncertainty exceeds its budget | Safe state |
| **F-7** | Single wrong time measurement | Comparison with the uncertainty | The value is ignored |
| **F-8** | One of the redundant paths fails or loses frames | Path timeout, test of the copies | Report. The other path continues without a gap |
| **F-9** | The sender of a stream is silent | Minimum number of frames | Report |
| **F-10** | A sender exceeds its traffic | Filter in the switch, counter | The switch drops the excess. Report |
| **F-11** | Forged or repeated frames on a link with MACsec | Switch, counter | The switch drops the frames. Report |
| **F-12** | `Tick()` is called too late | Time between two calls | Report |
| **F-13** | The monotonic time runs backwards | Comparison with the last call | Safe state |
| **F-14** | The safe schedule cannot be applied | Read-back in the safe state | `kFault`. The integration has to react |

Every row has at least one test in `tests/`. A test with 3,000 operations injects random faults
of the switch and checks that a wrong schedule never stays longer than the time in section 7 of
the architecture, and that the safe state passes only the class 7.

## 4. Faults That Are Not Detected Here

| Fault | Where it has to be covered |
|-------|----------------------------|
| Corrupted or delayed content of a frame | End-to-end protection (A-1) |
| The switch reports the right schedule but does not follow it | Diagnosis of the switch, measurement of arrival times at the receiver |
| A slow drift of the time source within the uncertainty | Second time source or comparison of the clocks between control units |
| Common cause of both redundant paths, for example one power supply | Layout of the network, dependent failure analysis |
| Errors in the memory or processor that runs the library | Safety mechanisms of the processor, memory protection, watchdog |

## 5. Freedom from Interference

The library has no global variable. All data belongs to the objects that the integrator places
in the memory of a partition. The functions have no unbounded loop: the number of steps is
limited by the sizes of the tables in `TsnTypes.hpp`. The most expensive function is the delay
analysis in `Init()` and `UpdateSchedule()`; the periodic functions do not contain it.

(c) 2026 norxs Technology LLC
