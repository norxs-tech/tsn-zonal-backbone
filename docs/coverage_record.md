# Coverage Record

**Tools:** GCC 14, `-fcondition-coverage`, `tools/check_mcdc.py`
**Scope:** `src/` and `include/`, unit tests on the host

| Decisions | Version 2.1.0 | Version 2.2.1 |
|---|---:|---:|
| With several conditions: conditions with MC/DC | 172 of 182 | **182 of 182** |
| With one condition: true and false | 202 of 208 | **207 of 208** |

CI runs the tool on every push. It fails if a condition is open that is not in the table below, and
also if a decision of the table is complete.

## Open decision

| File | Decision | Reason |
|---|---|---|
| `src/TsnOrchestrator.cpp` | `TSN_RETURN_IF_ERR(gates_.Prepare(config.ports[i]));` | `CheckConfig()` has accepted the same configuration before. `Prepare()` checks it again for callers that use the module alone |

## Reached only by fault injection

The counter of rejected measurements stops at its largest value. The test sets the private member of
`PtpClockManager` shortly before this value, because no test can count to 2^32. The production code is
the same as without the tests.

## Check of the tests

Coverage shows that a condition was exercised, not that a test would notice an error in it. Each of
the 10 conditions that were open before was therefore replaced by a constant, one at a time. The tests
found every replacement; the tests of version 2.1.0 had found none.

## Choice of the tool

Clang 18 reports six more open conditions, in `FrerManager::Check()` and `TsnOrchestrator::Tick()`. It
does not record a decision in front of a conditional operator that selects an object, as in
`return (a && b) ? Status::Ok() : Status::Err(code);`, and shows such a decision as not covered in
every case. The tests of version 2.1.0 already contain the values that these conditions need.

## Not measured

- Coverage on the Cortex-A35.
- The fitness of compiler and gcov for this purpose (ISO 26262-8, clause 11).
