# Direct Win32 UnhandledExceptionFilter (AMD64)

This ordinary PE imports UnhandledExceptionFilter and
SetUnhandledExceptionFilter from the exact Windows error-handling API-set
contract (also used by UCRT) and checks the public Kernel32 forwarder and
KernelBase entry identify the same function. It constructs a normal
customer-software EXCEPTION_RECORD with a real current guest CONTEXT
captured by RtlCaptureContext. The API invokes the genuinely registered
application filter with the original supplied EXCEPTION_POINTERS and
returns its LONG decision to the caller. This is not RaiseException, does
not require reaching the process root, does not perform first-chance frame
search, never installs a caller-supplied context, and does not terminate
the process as part of its API return.

The scope is an ordinary non-debugger, non-nested, non-chained AMD64 guest
software record with valid explicit pointers and same-thread stack origin.
No-registration and a callback returning ContinueSearch follow pinned
Wine's no-debugger fallback decision ExecuteHandler. An explicit callback
decision (including -1) is returned as a LONG to the caller; actual
exception continuation is not attempted. Reentrant/nested, foreign-worker
context, invalid pointer or callback mapping, system/hardware code and
debugged guest cases explicitly decline handling with ContinueSearch.
There is no host debugger crash UI or resource-write exception emulation.
This does not claim native error/fault or stock Notepad compatibility.

The two Worker-only cases distinguish an actual guest worker's own
captured context (filter executes on that worker) from an explicit record
pointing to the main guest thread's earlier captured context (refuses).
Normal successful and declined calls all return to the app. The sole
stdout witness comes from the owned guest application filter; no fixture
DLL, JS relay or scratch-specific core entry is involved.

    ZIG=/path/to/zig node lib/tests/direct-unhandled/build.mjs /tmp/direct-unhandled-pe
    CHROME=/path/to/chromium node lib/tests/direct-unhandled/check.mjs RUNTIME /tmp/direct-unhandled-pe
