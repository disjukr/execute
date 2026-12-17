# Browser window alpha blending

The regular AMD64 GDI32 exports `GdiAlphaBlend` for windows and memory DCs.
The image list implementation retains a narrower contract for its icons.
Build a diagnostic DLL for that contract with
`node lib/build.js --with-tests --with-compact-gdi-alpha-fixture BUILD`
and select `BUILD/assets/gdi32-compact-alpha-fixture.dll` in the probe.
Pass `--ordinary` to check the regular renderer instead.

The diagnostic call is same-owning-thread, identity-mapped, same-size and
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

The ordinary probe also stretches a translucent pixel into the transparent
last row. The core test in `lib/tests/fixtures/gdi-images.c` covers memory
destinations and calls through both GDI32 and MSIMG32.

    node lib/wine/compact-gdi-alpha/build-probe.mjs /tmp/compact-alpha-probe
    CHROME=chromium node lib/wine/compact-gdi-alpha/check-browser.mjs BUILD /tmp/compact-alpha-probe
    CHROME=chromium node lib/wine/compact-gdi-alpha/check-browser.mjs BUILD /tmp/compact-alpha-probe --ordinary

The AMD64 probe paints inside real BeginPaint and EndPaint on a registered
guest HWND. Chromium reads the resulting canvas RGBA to check channel order,
rounded blend, nonzero bottom-up source origin, two disjoint clips and
untouched pixels outside the clips. The icon-specific probe additionally
rejects invalid premultiplication, a nonopaque destination, scaling, invalid
bounds, unsupported sources and a nonidentity transform.
