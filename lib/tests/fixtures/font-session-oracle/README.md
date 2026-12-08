# Standalone font-session oracle

Run against a built Execute test runtime that includes compact GDI font
registration and enumeration:

```sh
node lib/build.js /tmp/execute-font-tests --with-tests
node lib/tests/fixtures/font-session-oracle/check.mjs /tmp/execute-font-tests
```

Set `ZIG` or `CHROME` if the defaults are not on PATH. The runner compiles
three AMD64 fixtures and serves only them, the test page, and the built assets
on loopback. It does not search for or load installed host fonts.

A separate validator guest uses the existing read-only guest file provider to
register an explicit test TTF and verify its enumeration and Korean metrics.
The test provider makes the exact staged catalog available only after this
check, and two distinct waiting guest processes then register and use those
bytes independently. Concurrent malformed and absent sessions use the same
virtual paths but cannot receive another session's catalog. Cancellation
abandons both live waiters without publishing the staged catalog.

The virtual latch and acknowledgments are fixture instrumentation, not new
guest APIs. Font records remain private to each guest process. The oracle
shows that an immutable catalog can be transported across a session and
consumed by the real compact GDI implementation; it does not implement
automatic catalog hydration, production session readiness,
`GdiWaitForTextReady`, full Wine integration, or Notepad readiness.
