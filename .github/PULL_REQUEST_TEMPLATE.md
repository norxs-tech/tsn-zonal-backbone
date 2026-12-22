## Summary

<!-- What does this change do, and why? -->

Closes #

## Checklist

- [ ] No heap allocation, exceptions or dynamic containers in `src/` and `include/`
- [ ] Every index and every value from the network or the configuration is checked
- [ ] New or changed behaviour has a test that fails without the change
- [ ] All tests pass with AddressSanitizer and UndefinedBehaviorSanitizer
- [ ] `CHANGELOG.md` is updated, and `docs/` if a method, a limit or a reaction changes
- [ ] `NOTICE` and the bill of materials are updated (`python3 tools/generate_sbom.py`)

Please report vulnerabilities in private, see `SECURITY.md`.
