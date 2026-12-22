# Security Policy

norxs Technology LLC

This policy covers the tsn-zonal-backbone reference implementation. It follows the
**OpenChain Security Assurance Specification (ISO/IEC 18974)** and the
**NIST Cybersecurity Framework**. The mappings are in
[`docs/compliance/openchain.md`](docs/compliance/openchain.md) and
[`docs/compliance/nist-csf-mapping.md`](docs/compliance/nist-csf-mapping.md).

---

## Supported Versions

| Version | Supported |
|---------|-----------|
| 2.0.x   | Yes |
| 1.x     | No. Please update: these versions lose redundant streams and can write outside their tables, see [CHANGELOG.md](CHANGELOG.md) |

---

## Reporting a Vulnerability

If you discover a security vulnerability in this repository, please report it
**privately** — do not open a public GitHub issue.

- **Email:** security@norxs.com (subject line: `[SECURITY] tsn-zonal-backbone`)
- **Web:** https://www.norxs.com/ — contact form (select security topic)

Please include:

1. Affected file(s) and commit hash or release version
2. A description of the vulnerability and its potential impact
3. Steps to reproduce, for example a configuration or a test case
4. Any suggested remediation, if available

### What to expect

| Stage | Target |
|-------|--------|
| Acknowledgement of report | within 2 business days |
| Initial triage and severity assessment (CVSS v3.1) | within 7 business days |
| Fix for critical and high severity | within 30 days |
| Fix for medium and low severity | within 90 days |
| Coordinated disclosure | after fix is released, credit given unless anonymity requested |

---

## Scope Notes for This Reference Implementation

The following properties are known and documented in the README under "Status and
Limitations":

- **A forged time source can move the clock within its stated uncertainty** when the link has
  no MACsec.
- **Sequence numbers of redundant streams have no authentication.** On a link without MACsec,
  a forged frame with the next number is handed on, and the real one is discarded as a copy.
- **An attacker who floods a link** causes a report. The filters of the switch have to stop
  the frames.

A way to write outside a table, to move the clock beyond its stated uncertainty, to block a
redundant stream for good with a few frames, to lead the backbone into the safe state with
forged frames alone, or to keep it from the safe state is in scope and very welcome.

---

## Security Verification Applied to This Repository

- AddressSanitizer and UndefinedBehaviorSanitizer on all tests, with GCC and Clang
- Random values in every field of the time measurements
- Random faults of the switch
- CodeQL, cppcheck and clang-tidy on every push
- Scan for heap allocation, exceptions and dynamic containers
- Actions of the workflows pinned to a commit

---

*(c) 2026 norxs Technology LLC. All rights reserved.*
