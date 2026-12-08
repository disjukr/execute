# Opt-in compact GDI window alpha blend

This diagnostic compact GDI DLL is created by
`node lib/build.js --with-tests --with-compact-gdi-alpha-fixture BUILD`
as `BUILD/assets/gdi32-compact-alpha-fixture.dll`. It is not a default
GDI32 replacement. The fixture explicitly uses that asset as its guest
`gdi32.dll`; the regular asset retains the old export surface.

The admitted call is same-owning-thread, identity-mapped, same-size and
strictly in both device rectangles. Selection is an owned 32-bit DIB
section with signed row storage; the destination is an actual compact
RGBA browser HWND paint HDC at backing scale one. The blend function is
`AC_SRC_OVER`, flags zero, constant alpha 255 and `AC_SRC_ALPHA`.
The source is captured under typed DC/bitmap references before
premultiplication validation. Existing destination visible/application
clips are preserved. Every affected destination A byte is checked for 255
before any destination writes. Initially transparent compact backing is
not assumed opaque: paint an opaque layer first. RGB channel rounding
agrees with Wine's [blend_argb primitive](https://github.com/wine-mirror/wine/blob/6a4bd25bb98dd0a840bef4a5ee8e8f4e07f3a987/dlls/win32u/dibdrv/primitives.c);
the window byte order is RGBA, while the DIB is BGRA.

No memory destination, source-window read, scaling/mirroring, different
blend modes, partial source bounds, transparent destination composition,
cross-thread operation, default export, or COMCTL change is implied.

    node lib/wine/compact-gdi-alpha/build-probe.mjs /tmp/compact-alpha-probe
    CHROME=chromium node lib/wine/compact-gdi-alpha/check-browser.mjs BUILD /tmp/compact-alpha-probe
    CHROME=chromium node lib/wine/compact-gdi-alpha/check-browser.mjs BUILD /tmp/compact-alpha-probe --expect-no-alpha

The AMD64 probe paints inside real BeginPaint and EndPaint on a registered
guest HWND. Chromium reads the resulting canvas RGBA to check channel order,
rounded blend, nonzero bottom-up source origin, two disjoint clips and
untouched pixels after both a late invalid source pixel and a late
nonopaque destination. Additional negatives reject scaling, bounds, source
class, incorrect parameters and a nonidentity transform. No app manifest or
Notepad startup is part of this test.
