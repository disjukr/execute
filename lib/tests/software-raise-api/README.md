# Ordinary AMD64 error-handling API-set fixture

This EXE imports the actual UCRT error-handling API-set contract
\`api-ms-win-core-errorhandling-l1-1-0.dll\` for both
\`SetUnhandledExceptionFilter\` and \`RaiseException\`. It verifies that the
bundled KernelBase and Kernel32 forwarders resolve to the same PE addresses.
There is no fixture DLL, console relay, native host call, or test-only Raise
entry: its real \`RaiseException\` runs the pinned Wine record constructor and
bundled NTDLL's pinned AMD64 original-context frontend. The scratch browser
server provides the actual built runtime assets and does not alter them.
Console output is only a witness from the guest filter itself.

The AMD64 software dispatcher walks guest frames with Wine's SEH routines.
Mode K checks the exception arguments, establisher frame and handler data,
then resumes after the call to RaiseException via the captured context.

The runtime implements the process-owned pointer exchange (including
across Workers, NULL and returning the displaced pointer), and terminal
software dispatch for ordinary customer-defined Win64 exceptions originating
in the admitted primary EXE stack. Real static root exhaustion is required;
registered language candidates, missing metadata or unsupported frames
cannot invoke the top-level filter. The filter runs with the pinned original
guest record and context on the originating thread, as independently checked
by the fixture. The process's genuine terminal result preserves the initial
unsigned software exception status for ContinueSearch/ExecuteHandler, and
invalid or noncontinuable dispositions receive their documented failure
statuses. The terminal filter cannot resume the interrupted frame.

Debugger routing, arbitrary hardware exceptions, public UnhandledExceptionFilter,
kernel faults, child roots, normal process-attach failures
and most system exception codes are not implemented by this subset. They do
not return apparent success or call the top filter by guesswork. The ordinary
32-bit helper paths and a native-host NTDLL selection are not redirected.
These tests are not evidence of a stock UCRT/Notepad application pass.

    ZIG=/path/to/zig node lib/tests/software-raise-api/build.mjs /tmp/software-api-pe
    CHROME=/path/to/chromium node lib/tests/software-raise-api/check.mjs RUNTIME /tmp/software-api-pe

Use the exact lib/browser/process-group.js in RUNTIME for Chromium; with no
CHROME only the non-child Node/Wasm modes run.

The cumulative preflight additionally imports HeapQueryInformation through
api-ms-win-core-heap-l1-1-0.dll, the exact real installed-UCRT binding that
followed the exception imports. It queries the live guest process heap and
checks the stable published heap slot, the assigned KernelBase/Kernel32 SEH
slots, Kernel32's real pseudo-handle getters, and NTDLL's appended ordinal.
Both contracts are ordinary PE imports; no proprietary executable is used.
