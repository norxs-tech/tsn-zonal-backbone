# NIST Cybersecurity Framework 2.0: norxs tsn-zonal-backbone

**Revision:** 2.2.4
**Date:** 2026-12-28
**(c) 2026 norxs Technology LLC. All rights reserved.**

This document maps the library and the way we develop it to the six functions of the NIST
Cybersecurity Framework 2.0. It is a self-assessment.

**[P]** is a property of the product, **[D]** a practice in this repository.

| Function | Category | Implementation |
|----------|----------|----------------|
| **GOVERN** | GV.OC Organizational Context | [D] Purpose, scope and limits in [`README.md`](../../README.md) |
| | GV.PO Policy | [D] [`SECURITY.md`](../../SECURITY.md), [`CONTRIBUTING.md`](../../CONTRIBUTING.md), [OpenChain mapping](openchain.md) |
| | GV.SC Supply Chain Risk Management | [D] SPDX bill of materials, compared with the source tree in CI; workflow actions pinned to a commit; dependency review for pull requests |
| **IDENTIFY** | ID.AM Asset Management | [D] Bill of materials |
| | ID.RA Risk Assessment | [D] Faults and forged values in the [safety concept](../safety_concept.md), limits of the design in [`SECURITY.md`](../../SECURITY.md) |
| | ID.IM Improvement | [D] Every change of the behavior comes with a test ([`CONTRIBUTING.md`](../../CONTRIBUTING.md)) and an entry in [`CHANGELOG.md`](../../CHANGELOG.md) |
| **PROTECT** | PR.AA Identity Management, Authentication and Access Control | [P] MACsec channels are set up before the start. The clock accepts one configured source |
| | PR.DS Data Security | [P] Authentication and, as an option, encryption of the frames by MACsec in the switch. The library keeps no copy of a key |
| | PR.IR Technology Infrastructure Resilience | [P] Stream filters limit every sender; redundant paths; a window of the schedule that belongs to the safety class alone |
| **DETECT** | DE.CM Continuous Monitoring | [P] Read-back of the schedules, counters of MACsec and of the filters, supervision of clock and paths |
| | DE.AE Adverse Event Analysis | [P] Findings by cause, log of 64 transitions with time, reason and findings |
| **RESPOND** | RS.MA Incident Management | [D] Process for vulnerabilities of the library in [`SECURITY.md`](../../SECURITY.md) |
| | RS.MI Incident Mitigation | [P] Values that cannot be right do not move the clock; the safe state closes all gates except the one of the safety class |
| **RECOVER** | RC.RP Incident Recovery Plan Execution | [P] Return from `kDegraded` when no finding has occurred for the recovery time; new start after the safe state through `Init()` |

Monitoring of a vehicle fleet, evaluation of incidents and communication with authorities
belong to the cybersecurity management system of the manufacturer.

(c) 2026 norxs Technology LLC
