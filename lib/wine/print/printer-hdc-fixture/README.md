# Private AMD64 printer HDC metrics control

Build the dedicated test DLL using `buildBuiltins(zig, wine, work)` from
`lib/process/builtins-pe.js` and `buildGui(zig, wine, work, out,
{printerMetricsFixture:true})` from `lib/wine/dlls/build.js` against the
pinned Wine checkout. Then run:

```sh
ZIG=zig node lib/wine/print/printer-hdc-fixture/check.mjs BUILD OUT/gdi32-printer-metrics-fixture.dll
```

Only this variant provides the private `CreateFixturePrinterDC` fixture
constructor. It builds an actual guest HDC with a distinct physical-device
identity and an immutable validated C profile. The printable coordinates
start at zero. `DeleteDC` with the owning thread retires the exact numeric
HDC; reusing the low table index does not revive the old generation. No
printer raster, output, Win32 printing entry points, HWND or host exists.
The regular memory DIB remains drawable. Cross-thread behavior is not tested.
