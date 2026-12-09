# AMD64 guest display metrics control

Build and run this isolated Chromium fixture, with Zig and Chromium available
as `ZIG` and `CHROME` if needed:

```sh
node lib/build.js --with-tests --with-gdi-display-metrics-fixture BUILD
node lib/tests/fixtures/gdi-display-metrics/check.mjs BUILD BUILD/assets/gdi32.dll --expect-missing
node lib/tests/fixtures/gdi-display-metrics/check.mjs BUILD BUILD/assets/gdi32-display-metrics-fixture.dll
```

The private build adds the real `CreateDCW` export to a separately named
fixture DLL. An authored PE verifies the default guest display's canvas
workspace dimensions in two differently sized sessions, display capabilities
and clip bounds, and rejects a zero area, an unsupported device, an unknown
driver, printer requests, and a caller-supplied mode. The unrelated compatible
memory DC still draws into a selected DIB. Display drawing and readback fail:
there is no guest desktop raster, no capture, and no host/printer backing.
The fixture checks explicit `DeleteDC` only, not creator-thread teardown or
resize of a live DC. The ordinary DLL still lacks the export.
