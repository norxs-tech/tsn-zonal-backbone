# Coverage Record

**Tools:** GCC 14, `-fcondition-coverage`, `tools/check_mcdc.py`
**Code:** `src/` and `include/`

| Decisions | Result |
|---|---:|
| With several conditions: conditions with MC/DC | **182 of 182** |
| With one condition: true and false | **208 of 208** |

CI runs the tool on every push. It fails if a condition is open, unless a table in this record lists
the decision with its file and the reason. The record lists none.

## Reached only by fault injection

- The counter of rejected measurements stops at its largest value. The test sets the private member of
  `PtpClockManager` just below this value, so that it does not have to count to 2^32.
- `Init()` checks every schedule twice: with the whole configuration before the first access to the
  switch, and when the schedule is stored. The test changes the schedule in memory between the two
  checks.

The production code is the same as without the tests.

## Check of the tests

A mutation check shows whether the tests notice an error in the code. 145 deliberate errors were placed
in the four files of `src/`, one at a time: conditions replaced by a constant, comparisons changed at the
limit, terms and statements removed. For each of them at least one test fails.

## Choice of the tool

Clang 18 reports six more open conditions, in `FrerManager::Check()` and `TsnOrchestrator::Tick()`. It
does not record a decision in front of a conditional operator that selects an object, as in
`return (a && b) ? Status::Ok() : Status::Err(code);`, and shows such a decision as not covered in
every case. The tests contain the values that these conditions need.

## Scope

The record covers the unit tests on the host. The vehicle programme repeats them with its compiler and
processor, and qualifies compiler and coverage tool (ISO 26262-8, clause 11).
