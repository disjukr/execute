# Private software Raise terminal filter

The test builds the pinned Wine AMD64 software RtlRaise frontend from Wine's
source, including its actual caller CONTEXT rewrite and EXCEPTION_RECORD
address. The authored EXE calls that frontend and registers a real guest
filter. A scratch-only instrumented Worker adapter transports the original
three captured Raise arguments and registration exchange to the private
Wasm/core functions. It doesn't synthesize a record, emulate a filter,
dispatch a host callback, or claim a production guest ingress. The compiled
pinned KernelBase Raise body is retained in the fixture build; this test
calls the real RtlRaise frontend directly.

The runtime validates the original same-thread guest stack and an ordinary
first-chance customer software record, proves no-handler exhaustion at the
currently entered primary EXE, and constructs EXCEPTION_POINTERS pointing to
the live original guest record and CONTEXT. The one process-owned
interlocked exchange cell is shared across threads; no Worker-local JS
owns it. At use the registered target must be executable nonwritable code
in a loader-owned image. Mapping generation is rechecked before its first
instruction, no loader or mapping writer lock is held across the callback,
and only bounded ordinary return can make a terminal decision.

Cases: ordinary search and execute-handler outcomes preserve original
unsigned status; absent registration does not call anyone; writable
registration cannot execute; noncontinuable/invalid dispositions are
distinct; continuation remains unsupported; true recursion from inside a
filter cannot call it twice; an authored hardware-status literal and a
real language-handler candidate do not reach the filter. Chromium also
checks actual guest child Worker pointer exchange with the original thread,
and refusal to dispatch in a child without an admitted entry root.
The filter itself checks exact Win64 pointer contents, captured registers,
same original TID and actual software exception arguments. Fresh process
runs prove registration is not inherited. No guest PE/API-set export,
browser production relay, hardware fault handler, generalized SEH,
debugger/VEH or live context resume is added by this step.

    ZIG=/path/to/zig node lib/tests/software-terminal/build.mjs /tmp/software-pe
    CHROME=/path/to/chromium node lib/tests/software-terminal/check.mjs RUNTIME /tmp/software-pe

With no CHROME only the non-child Node/Wasm modes run. RUNTIME/process-group.js
is the exact revision's browser worker parent when using Chromium.
