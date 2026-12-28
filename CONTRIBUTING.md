# Contributing to norxs tsn-zonal-backbone

norxs Technology LLC

Thank you for your interest in contributing. The rules below apply to every change.

## License Agreement

By submitting a pull request, you agree to two licenses for your contribution:

1. Everybody receives it under the **norxs Reference Implementation License v1.0** (see `LICENSE`).
2. norxs Technology LLC receives a perpetual, worldwide, irrevocable, royalty-free license to use,
   modify, sublicense and distribute it under other terms as well, including those of a commercial
   license.

You keep the copyright. Submit your own work only. If your employer holds rights to the code you
write, you need its permission first.

## Coding Standard

The code follows AUTOSAR C++14. CI checks these rules for `src/` and `include/`:

| Subject | Rule |
|---------|------|
| Language | C++14 without compiler extensions, no warning with the options of `CMakeLists.txt` |
| Memory | No `new`, `malloc` or dynamic container. Sizes are constants |
| Errors | No exceptions. Functions return a status |
| Loops | Bounded by the size of a table |
| Stack | At most 512 bytes per function |
| Arithmetic | Integers only. Upper bounds are rounded up. A comment or a check shows why a product stays below 2⁶⁴ |
| Indices | Every index, handle and path number from outside is compared with the size of its table |
| Time | Timeouts use the monotonic time of the caller, never the clock of the network |
| Results | A function that can fail returns `Status` and is marked with `TSN_NODISCARD` |

Access to a device belongs into an implementation of `SwitchHal`, outside this repository. The
library stays free of register addresses.

### File header

```cpp
// SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
/**
 * =====================================================================================
 * @file        [file name]
 * @brief       [What the file does and what its user has to know]
 * @project     tsn-zonal-backbone
 * @standards   [Standards that the file implements or follows]
 * @author      norxs-lab
 * @copyright   (c) 2026 norxs Technology LLC. All rights reserved.
 * =====================================================================================
 */
```

## Tests

- Every change of the behavior comes with a test that fails without the change.
- Coverage: at least 95 % of the lines and 90 % of the branches, and MC/DC for every condition
  (`python3 tools/check_mcdc.py`). CI checks all of them. An exception needs a row with file,
  decision and reason in `docs/coverage_record.md`.
- A change of the delay analysis keeps the comparison with the simulation, and adds an exact
  value for a schedule that has been calculated by hand.
- A new fault extends the table in `docs/safety_concept.md`.

```bash
cmake -B build -G Ninja -DNORXS_BUILD_TESTS=ON -DNORXS_ENABLE_SANITIZERS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

## Pull Request Process

1. Fork the repository and create a branch from `main`.
2. Update `CHANGELOG.md`, and `docs/architecture.md` if a method or a time limit changes.
3. Run `python3 tools/generate_sbom.py` when files have been added, removed or changed.
4. Open a pull request against `main`. All CI jobs have to pass.

## Security Vulnerabilities

Please do not open a public issue or pull request. [`SECURITY.md`](SECURITY.md) describes
the private way.

## Contact

https://norxs.com · contact@norxs.com

(c) 2026 norxs Technology LLC
