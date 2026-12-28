# Changelog

The versions follow [Semantic Versioning](https://semver.org/).

## [2.2.4] - 2026-12-28

This release replaces all earlier ones.

- Upper bounds for the delay of every traffic class, calculated from the gate schedule and the
  declared traffic. A schedule that misses a deadline is refused before the switch is touched.
- Clock servo for IEEE 802.1AS messages of a fixed grandmaster. The clock states its own uncertainty and
  bridges the loss of its source until the budget of the configuration is used up.
- Removal of redundant copies according to IEEE 802.1CB, with supervision of every path.
- States of the backbone from the start to the safe state, periodic read-back of the schedules from the
  switch, MACsec channels, stream filters, and a log of the last 64 transitions.
- `SwitchHal`, the interface for the driver of the switch, and an example for the host.
- 108 unit tests on x86_64 and aarch64. They cover 100 % of the lines, functions and branches. MC/DC: 182 of
  182 conditions in decisions with several conditions. 145 deliberate errors in the code are all found.
- Source archive, SPDX bill of materials, results of the tests, SHA-256 checksums, and signed
  attestations of the origin and of the tests.

## Earlier versions

Versions before 2.2.4 are withdrawn and must not be used: some of them contain defects in safety and
security functions.
