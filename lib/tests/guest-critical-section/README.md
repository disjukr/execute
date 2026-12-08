# AMD64 critical section initialization and release

This verifies the scoped ordinary Win32PE exports InitializeCriticalSectionEx
(#76) and LeaveCriticalSection (#77). Initialization passes only writable,
aligned AMD64 guest lock spans and supports flags 0 or NO_DEBUG_INFO, using
the actual pinned Wine initializer. Leave uses Wine's real PE forwarder to
the runtime's existing NTDLL release path. Outside the admitted profile,
unsupported flags report ERROR_NOT_SUPPORTED without modifying the caller's
storage, not pretending to initialize other lock modes. The
real authored PEs import InitializeCriticalSectionEx and LeaveCriticalSection
from either KernelBase or the exact UCRT synchronization API-set. They use
the existing actual Kernel32 EnterCriticalSection and verify returned guest
ownership, recursion, last error, and the real caller's Win64 lock memory
layout. The explicit no-debug/default-flags profile expects no allocated
debug record or external semaphore, and rejects unsupported flags without
modifying the output. No OS-version-dependent initialization is represented.

The Chromium case uses two actual guest Workers sharing the same lock. The
primary holds two nested entries; a waiter must increment the real Wine
lock count and block. The first Leave retains ownership. Only the last
Leave allows the waiting thread to acquire, release and return its actual
exit status. The lock ends idle with no external resource to tear down for
this admitted scope. This fixture does not implement or assert general
DeleteCriticalSection, full flag support or other UCRT missing exports. The earlier UCRT InitializeCriticalSectionAndSpinCount
entry remains a separate missing request, not affected by this work.

    ZIG=/path/to/zig node lib/tests/guest-critical-section/build.mjs /tmp/cs-pe
    CHROME=/path/to/chromium node lib/tests/guest-critical-section/check.mjs RUNTIME /tmp/cs-pe

Runtime must contain its own process-group.js. Omit CHROME for Node. Use
`--expect-missing` on public 8ca6b5e, where both imports fail before any
worker, which is the verified red checkpoint. No mock success is allowed.
