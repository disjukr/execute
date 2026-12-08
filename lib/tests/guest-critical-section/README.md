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
DeleteCriticalSection, full flag support or other UCRT missing exports.

`--spin` selects distinct AMD64 PE fixtures for the earlier UCRT binding
`InitializeCriticalSectionAndSpinCount` (KernelBase #78). It uses the same
real no-debug Wine guest initializer as the scoped Ex implementation.
For that guest, the reserved high bit is masked and a single configured
guest processor disables spin. Zero is literal in this profile: it does
not reproduce Windows native adaptive-spin tuning or depend on an OS
version. The test checks six inputs, preserved LastError, recursion
and actual releasing of a contended lock by the originating worker.
Node asserts that its guest has one configured CPU; Chromium checks the
guest count set by the browser engine.


    ZIG=/path/to/zig node lib/tests/guest-critical-section/build.mjs /tmp/cs-pe
    CHROME=/path/to/chromium node lib/tests/guest-critical-section/check.mjs RUNTIME /tmp/cs-pe

Runtime must contain its own process-group.js. Omit CHROME for Node. Use
`--expect-missing` on public 8ca6b5e, where the scoped Ex imports fail before any worker. To verify the older
spin binding, add `--spin` to both commands, and use `--spin --expect-missing`
against the otherwise unchanged pre-spin runtime (08c7870). No mock
success is allowed.

Use `--wait` in place of `--spin` for the independent UCRT nonalertable
`WaitForSingleObject` import. Three actual AMD64 PE fixtures import it via
KernelBase (#79), the UCRT synchronization API-set, or plain Kernel32.
Node checks binding and PE export address identity; Chromium runs real
guest workers and verifies polling, finite timeout while a sibling is
suspended, successful completion and repeat wait, and invalid/closed
handles with LastError. This does not add alertable waiting or assume other
object families are supported. The pre-forward runtime still succeeds for
the plain Kernel32 path and rejects the two new paths.

Use `--enter` for authentic UCRT `EnterCriticalSection` binding. Both
AMD64 variants actually import Enter through KernelBase (#80) or the
synchronization API-set, not through their Kernel32 import library.
A second NTDLL import proves that the public named/ordinal entry resolves
to the exact same `RtlEnterCriticalSection` code. Actual recursive
acquisition and last-release wake are verified in Chromium; the waiting
worker also observes preserved LastError through the contended acquisition.
The unchanged prior runtime is red for both routes before entry.
