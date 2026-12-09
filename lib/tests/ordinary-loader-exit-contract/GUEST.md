# Execute eager binding probe

This AMD64 freestanding pair checks the loader independently of the native
thread/ownership oracle. It only uses `ExitProcess` and the existing
`GetModuleHandleW` contract in the positive control. The second image adds
exactly one eager import under
`api-ms-win-core-libraryloader-l1-1-0.dll`: `FreeLibraryAndExitThread`.
The check validates the actual PE import lists before load. No import CRT,
fallback DLL, or `FreeLibrary` is used. The probe never calls the combined
function.

```text
node lib/tests/ordinary-loader-exit-contract/build-guest.mjs build/exit-guest
node lib/tests/ordinary-loader-exit-contract/check-guest.mjs lib/dist build/exit-guest
```

With the stock runtime, the control exits with code 42 and the probe must
fail specifically on the extra export. After an implementation is available,
`--expect-bound` requires both images to exit with code 42. That is still a
binding test, not a test of the function's thread or reference lifetime.
