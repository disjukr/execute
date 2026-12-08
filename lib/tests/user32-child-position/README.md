# Opt-in compact owned child placement

`SetWindowPos` here is the ordinary window-placement API exported only by
`user32-child-position-fixture.dll`. This AMD64 diagnostic also includes
the already existing Unicode Edit and owner-modal fixture support, so both
can be exercised without modifying their original assets or tests. It
needs the exact selected guest-local USER32 bytes, their matching Edit
callback registration, visible-child opt-in, and a separate placement flag.

This subset moves/resizes a visible, enabled, same-thread/desktop,
undecorated live child in parent-client coordinates. It preserves the
same HWND, WndProc, DC, z-order and focus; validates the real parent chain;
updates the Wine geometry, actual browser child/clip and existing raster;
and calls the current guest WndProc with true WINDOWPOS changing/changed
messages. The default WndProc can emit actual WM_MOVE/WM_SIZE for the
committed client geometry. Explicit preflight checks reject unsupported
requests without guessing a position.

This is the prerequisite for the buddy Edit in Wine COMCTL32's ALIGNRIGHT
path, not the spinner. No zero-size creation, FRAMECHANGED/nonclient
calculation, z-order, activation change, inter-thread marshaling, native
host GUI, capture, generic child input, modal API, vertical UpDown, or print
dialog capability is added. An independent probe-only trusted click on an
attested Edit canvas validates actual ancestor clipping and geometry
generations before delivering the real guest pointer events.

```sh
node lib/build.js --with-tests --with-user32-child-position-fixture /tmp/pos
ZIG=zig CHROME=chromium node lib/tests/user32-child-position/check.mjs /tmp/pos
ZIG=zig CHROME=chromium node lib/tests/user32-child-position/check.mjs /tmp/pos --expect-ordinary
ZIG=zig CHROME=chromium node lib/tests/user32-child-position/check.mjs /tmp/pos --expect-disabled
ZIG=zig CHROME=chromium node lib/tests/user32-child-position/check.mjs /tmp/pos --expect-bad-digest
```
