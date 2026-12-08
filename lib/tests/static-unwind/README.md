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

## Proving first-chance search exhaustion

The private search preserves the input CONTEXT and reports either one real
Windows language-handler candidate or reaching a proven process entry root.
The core records the initially entered main EXE PC; only an unwind through
the registered runtime function that contains that PC, consuming the exact
original Win64 outer return slot and landing at its synthetic return gate,
can describe exhaustion. The same gate also serves nested guest callbacks,
so its address by itself is not a proof. The root exception report is scoped
to the initial main thread, not DLL process attach or child worker wrappers.
The search never invokes a handler; results and every descriptor must be
checked again when a future consumer invokes a callback.

The same test command exercises the compiler-generated C entry and caller
with actual metadata (R), a real language-handler candidate that doesn't run
(T), missing registered metadata (Q), and a real FLS cleanup callback on the
same originating thread whose synthetic return gate cannot establish root
exhaustion (J). All guest programs complete normally, and the safe inspection
does not raise, terminate, resume, install a crash filter, or modify the live
register file. The candidate budget is 32 frames; an incomplete or unsupported
search never means no handler.
