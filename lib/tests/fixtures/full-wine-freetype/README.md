# Full Wine font acceptance probes (source only)

These three AMD64 PE probes are for Execute's **same-plane pinned Wine GDI32
and Win32u**, not the compact GDI32 substitute. They neither implement font
syscalls nor build FreeType. The Execute repository pins Wine and unkernel,
but has no FreeType engine source pin. Wine's similarly named C files are
adapters and the existing upstream diagnostic PE build explicitly uses
`--without-freetype`. No system package, native host font or vendor download
is used here.

Build out of tree with the exact Wine PE images:

```sh
node lib/tests/fixtures/full-wine-freetype/build.mjs /tmp/execute-font-probes \
  /path/to/pinned/gdi32.dll /path/to/pinned/win32u.dll
```

Set `ZIG` if it is not on PATH. The build checks the generated PEs' exact
GDI32 named imports for each tier against the real pinned GDI32 export table.
With Win32u supplied, it also checks the pinned AMD64 syscall bodies' first
instructions and immediates for the central font chain (including the
unimplemented readiness stub). This is a compile/import check, **not a
runtime pass**.

A future runner must supply `lib/tests/fixtures/execute-metrics.ttf` as
read-only `C:\Fixture\ExecuteMetrics.ttf`, using the selected same-plane
Win32u provider and full Wine GDI32. Do not add the compact GDI32 to make
an unsupported case succeed. Each executable returns 42 only on success:

1. `owned-metrics.exe`: malformed input fails; explicitly registered bytes
   remain consumable after the caller overwrites them; real HFONT selection
   on same-plane HDC produces distinctive metrics; retiring a resource is
   not a repeated no-op success and a live selection outlives retirement.
2. `outline.exe`: also verifies the actual selected face and exact source
   `GetFontData` bytes, Latin/Hangul glyph IDs and missing-glyph marking,
   consistency of measured advances, and two opposite-winding real quadratic
   outlines. A fresh selection after full release may fail or fall back, but
   must not reopen the old bytes.
3. `raster.exe`: also verifies real Latin/Hangul ink, the interior hole and
   untouched background in an owned 32-bit top-down DIB. It avoids relying on
   one rasterizer version's exact edge pixel pattern.

Pinned Wine AMD64 dispatch landmarks (service number / argument slots):

- Register/select: `NtGdiAddFontMemResourceEx 0x1087/5`,
  `NtGdiRemoveFontMemResourceEx 0x125a/1`, `NtGdiHfontCreate 0x1233/5`,
  `NtGdiSelectFont 0x126e/2`, `NtGdiGetTextMetricsW 0x1229/3`.
- Actual identity/outline: `NtGdiGetTextFaceW 0x1228/4`,
  `NtGdiGetFontData 0x11fe/5`, `NtGdiGetGlyphIndicesW 0x1204/5`,
  `NtGdiGetGlyphOutline 0x1206/8`, `NtGdiGetTextExtentExW 0x1227/8`.
- Same-plane raster: `NtGdiCreateCompatibleDC 0x10ae/1`,
  `NtGdiCreateDIBSection 0x10b0/9`, `NtGdiSelectBitmap 0x126b/2`,
  `NtGdiExtTextOutW 0x11c9/9`, `NtGdiDeleteObjectApp 0x118f/1`.
- `NtGdiWaitForTextReady 0x129c/0` is only a generated pinned Wine stub;
  none of the fixture PEs imports it.

The contour parser follows the
[Win32 GetGlyphOutlineW native outline layout](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-getglyphoutlinew).
The separate read-only outline inspector and raster stages are unrun until a
real same-plane font provider can service their imports.

This is not a readiness implementation. After a real backend can atomically
install an explicit immutable generation in the full Wine plane, prove the
same exact font data and at least one real outline from the **same calling
process and generation** before treating any readiness acknowledgment as
valid. Verify a late process, missing/failing provider, and cancellation
separately. Do not add `GdiWaitForTextReady` to this fixture, turn the pinned
stub into unconditional success, or treat a file/add API count as readiness.
