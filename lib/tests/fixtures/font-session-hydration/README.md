# Atomic guest font hydration oracle

Run against a built Execute test runtime from the **same checkout**:

```sh
node lib/build.js /tmp/execute-font-tests --with-tests
node lib/tests/fixtures/font-session-hydration/check.mjs /tmp/execute-font-tests
```

The standalone runner uses a temporary Unix compiler shim and the standard
compact GDI generated-source path. It links a separate test overlay that
includes the actual `gdi32.c` implementation, checks that the two test
exports are not present in the standard runtime DLL, and runs Chromium on
loopback. Set `ZIG` and `CHROME` if needed.

Two isolated process groups receive an explicit immutable fixture lease.
Each starts a consumer and a genuine late process after the first exits.
Their built-in compact selector and enumeration see a newly hydrated pair
of real TrueType fonts only after an entire generation has passed parsing.
The lease with a valid first and malformed second face publishes neither,
including on retry, without disturbing an already selected private font.
Test teardown proves there are exactly two provider records after repeated
success, checks that public application removal cannot remove provider
registrations, and verifies a selected face survives provider teardown only
until it is deselected.

The two local font variants are derived from the project's authorized
original test face. Recreate them with `variants.py` (FontTools is only
needed for regeneration).

This is a test-only per-process hydration mechanism, not a production font
provider or session readiness service. The fixture virtual file and small
binary format are instrumentation, not a proposed guest ABI. No new shared
Worker operations, `GdiWaitForTextReady` binding, full Wine font support, or
installed Notepad execution are implied.
