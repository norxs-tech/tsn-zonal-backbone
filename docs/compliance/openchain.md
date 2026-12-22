# OpenChain — ISO/IEC 5230 and ISO/IEC 18974

**Project:** norxs tsn-zonal-backbone
**Revision:** 2.0.0
**Date:** 2026-12-22
**(c) 2026 norxs Technology LLC. All rights reserved.**

---

## 1. Purpose

norxs Technology LLC operates an open source program according to **ISO/IEC 5230:2020**
(license compliance) and **ISO/IEC 18974:2023** (security assurance). Both specifications
describe a program of the organisation. This document shows how this repository implements
it.

---

## 2. ISO/IEC 5230 — License Compliance

| Clause | Subject | In this repository |
|--------|---------|--------------------|
| 3.1.1 | Policy | norxs Open Source Policy (organisation); summary in section 4 |
| 3.1.3 | Awareness | [`CONTRIBUTING.md`](../../CONTRIBUTING.md), checklist of the pull request template |
| 3.1.4 | Program scope | All public repositories of `github.com/norxs-tech` |
| 3.1.5 | License obligations | [`NOTICE`](../../NOTICE) names every component with license and use |
| 3.2.1 | Access | contact@norxs.com, subject `[OSS-COMPLIANCE]` |
| 3.3.1 | Bill of materials | [`sbom/tsn-zonal-backbone.spdx.json`](../../sbom/tsn-zonal-backbone.spdx.json), SPDX 2.3, written by `tools/generate_sbom.py`. CI fails when it does not match the source tree |
| 3.3.2 | License compliance | The library contains no third-party source. GoogleTest (BSD-3-Clause) is used by the tests and is not distributed |
| 3.4.1 | Compliance artifacts | [`LICENSE`](../../LICENSE), [`NOTICE`](../../NOTICE), bill of materials, SPDX identifier in every source file |
| 3.5.1 | Contributions | [`CONTRIBUTING.md`](../../CONTRIBUTING.md), section "License Agreement" |

---

## 3. ISO/IEC 18974 — Security Assurance

| Clause | Subject | In this repository |
|--------|---------|--------------------|
| 4.1.1 | Policy | This document and [`SECURITY.md`](../../SECURITY.md) |
| 4.1.4 | Program scope | All public repositories of `github.com/norxs-tech` |
| 4.1.5 | Standard practice implementation | Tests with sanitizers, CodeQL, cppcheck and clang-tidy with every push; corrections described in [`CHANGELOG.md`](../../CHANGELOG.md) |
| 4.2.1 | Access | security@norxs.com, times for the answer in [`SECURITY.md`](../../SECURITY.md) |
| 4.3.1 | Software bill of materials | As in section 2 |
| 4.3.2 | Security assurance | Dependency review for pull requests, updates of the workflow actions by Dependabot. The library itself has no component that would have to be monitored besides the C++ standard library |

---

## 4. Rules

1. Every source file has an `SPDX-License-Identifier`.
2. Third-party source code does not become part of the library. Test and build dependencies
   are listed in `NOTICE` and in the bill of materials.
3. A change of a dependency updates `NOTICE` and the bill of materials in the same pull
   request.

Questions: contact@norxs.com

---

*(c) 2026 norxs Technology LLC. All rights reserved.*
