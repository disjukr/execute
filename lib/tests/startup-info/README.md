# AMD64 guest GetStartupInfoW

The embedded Kernel32 PE compiles the pinned Wine KernelBase implementation
from `dlls/kernelbase/process.c`. The Win64 guest writes the result and
takes its existing guest `PEB.FastPebLock` through the ordinary core lock
gates used by the Wine environment. It reports the current process's
`RTL_USER_PROCESS_PARAMETERS`, not metadata queried from the host. No
dispatch slot changes. The public AMD64 Kernel32 export is append-only
ordinal 71; the prior 70 export names, ordinals and targets remain unchanged.

The existing initial and child startup initialize their own guest
parameters. The current child-launch profile does not propagate custom
`STARTUPINFOW.dwFlags` or standard handle redirection; it rejects such
launches. Accordingly the normal tests compare fields to the live PEB and
require the caller's three standard-handle fields be left alone when
`STARTF_USESTDHANDLES` is absent. Mode X explicitly authors non-default
parameters in its own disposable guest process to verify pointer identity,
coordinates, `RuntimeInfo.MaximumLength` and conditional standard-handle
copies. It restores original guest parameters and does not test inheritance.

The two independent executables eagerly import GetStartupInfoW from
`kernel32.dll` and `api-ms-win-core-processthreads-l1-1-0.dll`, respectively.
Both check ordinal and named addresses against their actual resolved import
and default/nondefault fields. The Chromium case additionally runs actual
`CreateProcessW` from each probe and waits for its child. Each child validates
the same imports and records from its own launch, including image path.
No Windows/system PE fixtures or Worker instrumentation are required.

    ZIG=/path/to/zig node lib/tests/startup-info/build.mjs /tmp/startup-info-pe
    CHROME=/path/to/chromium node lib/tests/startup-info/check.mjs RUNTIME /tmp/startup-info-pe

Use the exact revision's `lib/browser/process-group.js` in RUNTIME if needed.
Omit CHROME for Node/Wasm; run with `--expect-missing` against the base
runtime to confirm both eager imports were missing.
