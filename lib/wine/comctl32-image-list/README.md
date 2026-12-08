# Opt-in Common Controls image-list lifetime probe

Run against a built Execute runtime from the same checkout:

```sh
node lib/build.js /tmp/execute-tests --with-tests
node lib/wine/comctl32-image-list/check.mjs /tmp/execute-tests
```

Set `ZIG` if necessary. The check cross-builds a private diagnostic
`comctl32.dll` and AMD64 PE in a temporary directory, runs both through the
actual Execute guest, and removes the artifacts. This directory is **not**
wired to the standard build or Shell DLL selection.

The module creates owned, initially empty `ILC_COLOR32` image lists with a
real `IImageList` vtable at the handle address. Only creation, dimensions,
empty count, QueryInterface (`IUnknown`/`IImageList`) and reference-counted
release are supported. Named handle APIs validate registry membership before
dereferencing. As with ordinary COM pointers, a released address is not a
valid handle and no indefinite stale-address guarantee is made if the heap
later reuses it. `IImageList2` and all mutation/draw/resource methods are
unsupported; no HICON, pixel list, mask, Shell `#71/#77` or index provider is
claimed.

## Next independent raster oracle

Start with a same-plane owned, opaque 32-bit BI_RGB DIB: copy two visibly
different exact-size tiles into private image-list storage, record actual
appended indices, then overwrite/delete the input bitmaps. Draw by both
named API and COM into an owned guest DIB and a test window's WM_PAINT HDC.
Verify exact interior BGR values and unchanged outside pixels from guest
DIB bytes and Chromium canvas, not a CSS icon or host placeholder. Exercise
negative index, foreign/dead image handles, clipping, and top-down/bottom-up
rows. That would be opaque-only coverage, not alpha or icon support.

A later alpha test needs real same-plane source-over on known premultiplied
BGRA (alpha 0, alpha 128 and fully opaque samples over a known background).
Legacy AND masks and guest HICON extraction/copy/destruction are separate.
Shell's borrowed system lists must not be confused with application-owned
handles, and all sizes must share a consistently published real index.
