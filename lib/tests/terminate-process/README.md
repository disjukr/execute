# AMD64 guest TerminateProcess (self only)

The embedded Kernel32 DLL adds ordinal 72, preserving its first 71 slots.
It calls the pinned Wine `kernelbase/process.c` implementation through one
append-only guest dispatch gate. That wrapper rejects NULL with the native
last-error mapping and calls the existing Wasm NtTerminateProcess bridge.
The bridge accepts only the current guest's pseudo handle and uses the
existing termination broker with the exact caller exit code. A successful
call never returns. The zero-handle path used by orderly ExitProcess stays
private; no browser worker, host OS, or access rules change.

The existing broker can look up process objects, but its Worker transport
currently interprets a successful termination as stopping the caller's
execution. The Win32 API therefore (deliberately) rejects even valid real
process handles with ERROR_INVALID_HANDLE, including a caller's child.
This is not support for cross-process termination, real handles to self,
or a public NtTerminateProcess export.

The authored direct and API-set AMD64 PEs both check NULL, invalid and
thread handles, then validate nonreturning self termination with the full
32-bit exit code. Under Chromium both launch a suspended child through
CreateProcessW, prove neither its real process nor thread handle can be
used to terminate it, then resume it and read the child's exact independent
self-termination result. In the run without a browser no child is created.
All work stays inside disposable guest processes.

    ZIG=/path/to/zig node lib/tests/terminate-process/build.mjs /tmp/terminate-pe
    CHROME=/path/to/chromium node lib/tests/terminate-process/check.mjs RUNTIME /tmp/terminate-pe

If needed, use the corresponding revision's lib/browser/process-group.js
in RUNTIME. Omit CHROME for Node/Wasm or pass --expect-missing against the
previous runtime to check the exact eager import failure.
