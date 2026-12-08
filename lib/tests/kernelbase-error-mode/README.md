# Compact KernelBase process error mode

The paired GetErrorMode and SetErrorMode exports keep one raw UINT in the
process's writable AMD64 PE image. Like the pinned Wine implementations in
`dlls/kernelbase/process.c` and `dlls/ntdll/unix/process.c`, the mode begins at
zero, and SetErrorMode returns the preceding value. The exchange is atomic.
Both exports preserve the caller's last error.

`node lib/build.js --with-tests <runtime>` adds two PE probes.
`node lib/tests/check.mjs <runtime>` tests direct KernelBase and
`api-ms-win-core-errorhandling-l1-1-0.dll` imports, raw bits, zero/reset,
last-error isolation, and named loader lookup into the same module.
With `EXECUTE_TEST_BUILD_DIR=<runtime>`, `node lib/tests/desktop.mjs` also
starts a real guest thread and a real child via
`tests/process-family.html?kernelbase-error-mode`. The thread changes the
parent process's mode; a newly mapped child starts at zero and writes its
own mode without changing the parent.

This covers the compact Wine behavior, not native Windows child mode
inheritance, architecture-specific alignment handling, hard-error dialogs,
Windows Error Reporting, the NT ProcessDefaultHardErrorMode syscall, or
thread-specific error policy. No host error state changes.
