# KernelBase FileTimeToSystemTime

AMD64 direct and pinned Wine timezone API-set. The wrapper delegates UTC
calendar fields to the bundled RTL and sets Win32 last error only on a
rejected sign-bit FILETIME without changing output. The exact signed
endpoint decodes to 30828-09-14 02:48:05.477 UTC. No host time or timezone
is involved, and there is no new Kernel32 forward.

Build with `node build.mjs FIXTURES` and run `CHROME=/path/to/chromium
node check.mjs RUNTIME FIXTURES` for all four locale variants. The optional
`--expect-missing` argument checks the real loader against the old baseline.
No installed Windows application is run by these tests.
