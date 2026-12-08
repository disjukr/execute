# AMD64 guest VerSetConditionMask

The four KernelBase locale PEs compile the identical pinned Wine
`dlls/ntdll/version.c` function as ordinary Win64 code at their new ordinal
73; previous entries and dispatch slots are unchanged. Wine's KernelBase
normally forwards to that function. The guest links its pure body directly
without exporting a second Win32 symbol from the compact NTDLL provider.

The two real eager imports are `kernelbase.dll` and
`api-ms-win-core-sysinfo-l1-2-0.dll`. Each checks named and ordinal import
identity, every combination of the eight known type bits and the entire
`BYTE` condition range, and values involving ignored type bits, priority
among multiple known bits, preserved 64-bit unrelated bits, OR instead of
replacement, and unchanged last error. The ordinary Node/Wasm and Chromium
Worker probes both run all four locale providers. No OS version policy,
VerifyVersionInfoW implementation, native Windows test, or Notepad readiness
is implied by this pure metadata calculation.

    ZIG=/path/to/zig node lib/tests/condition-mask/build.mjs /tmp/condition-mask-pe
    CHROME=/path/to/chromium node lib/tests/condition-mask/check.mjs RUNTIME /tmp/condition-mask-pe

Use the exact runtime build's process-group.js. Omit CHROME for Node/Wasm;
--expect-missing checks the two eager import failures on the public baseline.
