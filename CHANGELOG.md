# Changelog

All notable changes are listed here. The versions follow
[Semantic Versioning](https://semver.org/).

## [2.2.1] - 2026-12-24

### Added

- Tests for the 10 conditions that did not have MC/DC: a switch whose counters restart one by one,
  times more than 317 years apart, a clock with an impossible value, `Init()` in every state, and a
  port that waits for its schedule while another one fails.
- `tools/check_mcdc.py` and the CI job `mcdc`: MC/DC with GCC 14, open decisions in
  `docs/coverage_record.md`.

### Changed

- Terms for contributions in `CONTRIBUTING.md`: norxs may also pass contributions on under other
  terms, including those of a commercial license.
- `NOTICE`: trademarks, and the rights of others that the license does not cover.
- The release workflow can also be started by hand; it then creates the tag of the version.

## [2.1.0] - 2026-12-22

### Added

- The tests write their results as CSV files when `NORXS_RESULTS_DIR` is set.
- `tools/plot_results.py` draws the figures of the README from these files. The test
  `readme_figures` compares them with the results.

### Changed

- Documents revised, drawing of the structure added. The library is unchanged.

## [2.0.0] - 2026-12-22

The interfaces and the behaviour have changed.

### Added

- Upper bounds for the delay of every class, also with several windows per cycle, shared windows
  and gates that are always open. The tests compare them with a simulated port.
- Uncertainty of the clock as a value, with its derivation in `docs/architecture.md`.
- Limits for the learnt rate of the clock, checked in the configuration.
- Tests with a simulated oscillator, random faults of the switch and random time stamps, and 145
  deliberate errors that the tests have to find.
- CI with GCC, Clang and sanitizers, limits for coverage and stack, build for the Cortex-A35.
  Actions are pinned to a commit.
- Releases with source archive, bill of materials, checksums and an attestation of origin.
- SPDX license identifier in every source file, checked in CI.

### Changed

- `SwitchHal` describes functions of a switch in place of registers.
- `Tick()` and all inputs take the time of a monotonic clock as an argument.
- The permitted delay of a class at a port is the deadline of its traffic envelope.
- The grandmaster is part of the configuration.
- `AddMacsecChannel()` replaces `InitMacsec()`.

### Fixed

- Redundant streams: `SequenceRecovery` implements the vector recovery algorithm of
  IEEE 802.1CB. Every path has its own supervision, and missing copies are counted per period.
- Clock: the learnt rate is kept in holdover, the path delay is measured, wrong measurements are
  rejected, and the clock locks again after a loss of the source.
- Schedules: the delay of the lower classes includes the frame on the link and the end of a
  window that cannot be used. A base time in the past is moved to the future.
- Safe state: the library builds this schedule itself, reads it back, repeats failed attempts and
  reports `kFault` if a port does not accept it.
- `Init()` checks the configuration and the size of all tables before it changes the switch.
- One rejected MACsec frame or one failed read no longer changes the state; the way back from
  `kDegraded` to `kRunning` is implemented.

## Withdrawn versions

Versions 1.0.0 to 1.1.0 (June 2026) contain defects in safety and security functions and must not
be used.
