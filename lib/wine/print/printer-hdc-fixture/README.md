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
HDC; reusing the low table index does not revive the old generation. The regular memory DIB remains drawable. Cross-thread behavior is not tested.

The same variant offers test-only `BeginFixturePrinterPage` and
`EndFixturePrinterPage`, with a one-page 1 MiB ceiling. A new page owns a
white top-down printable BGRX DIB; it uses normal GDI clipping and raster
operations. End copies to an exactly sized separate buffer and retires the
private bitmap. DeleteDC discards an open page. The test checks real ink,
white pixels, reset on the next page, and that no raster exists outside a
page. This still has no public printing entry points, destination, HWND or
host connection.
