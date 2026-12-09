# Guest combined-release behavior oracle

This is separate from the native Ctrl+DLL oracle and the one-symbol binding
probe. Build the freestanding AMD64 sources and verify with a fresh local
Chromium profile:

```text
node lib/tests/ordinary-loader-exit-contract/behavior/build.mjs build/exit-behavior
node lib/tests/ordinary-loader-exit-contract/behavior/check-browser.mjs lib/dist build/exit-behavior
```

Set `CHROME` to the Chromium executable and `ZIG` if Zig is not on PATH.
Run the checker with `--expect-behavior` only against a candidate implementing
the combined operation.

The stock result checks a real guest thread using normal `ExitThread`:
the control survives, obtains the exact thread result, and can still see
the DLL. The combined image must fail specifically on the API-set's
`FreeLibraryAndExitThread` static binding. This expected rejection does not
test any combined behavior.

In future behavior mode, two independent guest sessions call the combined
API. The retained case first observes that an independent owner reference
keeps the DLL mapped, then transfers that counted reference to a cleanup
worker. The final case gives the first worker the only reference. Each case
requires the exact worker exit value, no resumed caller, one explicit
detach at final release, and a surviving control process. This uses no
ordinary `FreeLibrary` import, and neither passes a borrowed handle to the
combined API nor calls any DLL pointer after unload.
