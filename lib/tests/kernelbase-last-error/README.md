# KernelBase Win32 last error

Build the genuine ordinary Windows AMD64 KernelBase and an authored
eager import probe, then exercise them on a matching built runtime:

```sh
node lib/tests/kernelbase-last-error/build.mjs /tmp/execute-last-error-pe
CHROME=/path/to/chromium node lib/tests/kernelbase-last-error/check.mjs \
  /path/to/public-a269-runtime /tmp/execute-last-error-pe
```

The baseline runtime must have the old KernelBase without these two
exports. Node/Wasm checks the exact missing-export baseline and a true
cross-DLL round trip on the updated DLL. Chromium adds two concurrent
guest worker threads and verifies the parent and both children retain
separate Win32 last errors and NT statuses. The fixture also checks the
old resource error setter path via a failing GetCurrentDirectoryW,
both high-bit and zero DWORD values, and Kernel32/NTDLL interoperation
with the same guest TEB slot. No host Windows process or API is used.
