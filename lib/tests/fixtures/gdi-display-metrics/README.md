# AMD64 guest display metrics control

Run the production screen DC test with Zig and Chromium available through
`ZIG` and `CHROME`:

```sh
node lib/build.js --with-tests BUILD
node lib/tests/fixtures/gdi-display-metrics/check.mjs BUILD BUILD/assets/gdi32.dll --screen
```

The guest verifies that each `GetDC(NULL)` lease reports the current desktop
dimensions and clip bounds in two differently sized sessions. A compatible
memory DC can draw into its selected bitmap. Screen pixel access fails because
the browser uses individual window surfaces. The lease belongs to the acquiring
thread and is released through `ReleaseDC(NULL, dc)`.
The guest also checks that default-sized overlapped windows use the desktop
work area and that default height preserves an explicitly supplied width.

The direct `CreateDCW` comparison uses the optional fixture build.

```sh
node lib/build.js --with-tests --with-gdi-display-metrics-fixture BUILD
node lib/tests/fixtures/gdi-display-metrics/check.mjs BUILD BUILD/assets/gdi32.dll --expect-missing
node lib/tests/fixtures/gdi-display-metrics/check.mjs BUILD BUILD/assets/gdi32-display-metrics-fixture.dll
```

The separately named fixture DLL accepts the default display driver through
`CreateDCW`. The guest checks rejection of an empty desktop, an unknown driver,
an unsupported display device, a caller-supplied mode and an unconfigured printer.
