# Private static AMD64 unwind entry

This compatibility fixture is not a public Windows API and installs no exception
handlers. The sole worker/core entry inspects a separate AMD64 CONTEXT and
returns PE metadata, never jumps to the language handler, changes execution
registers or looks at hardware faults.

The worker takes map exclusion, verifies the two guest output spans and uses
its authoritative per-thread stack allocation. The Wine side tries the loader
section without waiting while map-exclusive. Only its static mapped-image
index is queried; the lifetime is held during inspection. Validate immutable RX
function code and read-only image headers, exception and unwind data before
calling the pinned bounded RtlVirtualUnwind2(EHANDLER). Only unchained
version-1 push and allocation records with no frame register are available
here. Candidates for Wine's epilogue parser are refused before it could follow
a tail branch to dynamic metadata. No reported metadata or caller VA renews
the loader/mapping lease; future use must revalidate. HandlerDataLimit is an
upper section boundary, not the verified length of a personality table.

The worker harness instruments the test-only copy of run.js solely to pass
the live authored guest's CONTEXT to the already linked private Wasm entry
while the frame is on the originating stack. The checked-in worker has no
activation path or new PE exports. Node and actual Chromium Workers check
normal caller/register/handler recovery, supported real prologue stack layout
without handler, missing metadata, epilogue ambiguity, out-of-stack access,
valid writable guest data misidentified as a stack, a deliberately writable
own PE unwind page, and an inaccessible output span. All failures preserve
both the input registers and output; all guests return normally.

After building a runtime, copy the exact revision's lib/browser/process-group.js
to RUNTIME if the package staging directory does not already have it:

    ZIG=/path/to/zig node lib/tests/static-unwind/build.mjs /tmp/static-unwind-pe
    CHROME=/path/to/chromium node lib/tests/static-unwind/check.mjs RUNTIME /tmp/static-unwind-pe

Omit CHROME for just Node/Wasm. This is a private prerequisite, not
SetUnhandledExceptionFilter, general SEH, or Notepad readiness.
