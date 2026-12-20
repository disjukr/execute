# DrawTextExW guest acceptance fixture

This opt-in AMD64 PE test does not redirect the loader. It eagerly imports
the same `USER32!DrawTextExW` entry as the Windows
11 Notepad sample. It registers the repository-authored geometric TrueType
face (including Latin and Korean glyphs), selects it on a real GDI memory
DC, and draws into an actual top-down 32-bit DIB. The runner only supplies
that read-only font file. It does not impersonate USER32, shape text,
measure fonts, or draw pixels.

```sh
node lib/tests/draw-text/build.mjs /tmp/execute-draw-text
node lib/tests/draw-text/check.mjs BASELINE_BUILD /tmp/execute-draw-text --expect-missing-export
node lib/tests/draw-text/check.mjs RUNTIME_BUILD /tmp/execute-draw-text --single-line
CHROME=/path/to/chromium node lib/tests/draw-text/check-browser.mjs RUNTIME_BUILD /tmp/execute-draw-text
```

The red check requires the specific eager missing USER32 import before
the fixture opens its font. The single-line check requires exit 42 and one
real font read in Chromium (open and close in Node). It is intentionally not
wired into the default test runner. Calling the Node checker without a mode
still runs the broader future fixture; the single-line port does not satisfy
that profile.

## Verified single-line profile

The compact AMD64 implementation supports `DT_SINGLELINE` with `DT_CALCRECT`,
`DT_NOCLIP`, `DT_NOPREFIX`, `DT_EXTERNALLEADING`, `DT_END_ELLIPSIS`,
`DT_WORD_ELLIPSIS`, horizontal alignment
and vertical alignment, on an already selected supported GDI TrueType
face in MM_TEXT. Margins apply to both measurements and drawing.
Printable ASCII and precomposed Hangul syllables use the compact GDI
provider's shared ordinal metrics and outline rasterization. This is not
general language shaping, kerning, or font fallback. Embedded controls,
mnemonics without `DT_NOPREFIX`, combining marks, supplementary or
bidirectional text, multiline, tab, path ellipsis, wrapping, or text
modification flags fail explicitly.

- `DT_CALCRECT` with a selected face: measured single-line Latin/Korean
  width plus caller margins, actual line height, preserved left/top,
  and `uiLengthDrawn`.
- Centered and right/bottom-aligned text translate actual DIB ink from
  the left/top reference. CALCRECT height and alignment use real measured
  extents and leave the DIB untouched.
- Wrong `DRAWTEXTPARAMS.cbSize`, a null DC and null text fail. The invalid
  parameter block leaves the caller's RECT and length untouched.
- Draw unclipped reference ink, choose a split that has real ink on both
  sides, then compare the clipped raster against those actual pixels.
  `DT_NOCLIP` must omit only the DrawText rectangle, not the existing
  DC region. This does not depend on an assumed glyph outline, font
  antialiasing mode or host CSS renderer.

Fixture exit groups: 1–7 font/DC/DIB setup, 8–13 initial/future layout and ABI
validation, 14–25 actual rendered ink and clipping, 26 resource release,
28–38 single-line measurement, unsupported modes and aligned raster.

## Dependencies and remaining coverage

1. **Already present**: `GetTextMetricsW` and total `GetTextExtentPoint32W`
   for explicitly registered selected TrueType faces and MM_TEXT. Existing
   guest DC window/viewport extent getters, region clipping, pen creation,
   line primitives, DIB sections and transparent background mode are real
   but are not substitutes for font painting.
2. **Layout prerequisites used here**: the live DC getter
   `GetGraphicsMode`, its compatible window/viewport Y-sign checks, and
   real `GetTextExtentExPointW` segment totals and fit. This follows the
   pinned USER32 path even for CALCRECT; total width must not depend on
   the fit limit. The future tab/prefix path also needs
   `GetTextExtentPointW`, Wine's alias of the total API.
3. **Painting prerequisite used here**: real `ExtTextOutW` for the same
   selected face and glyph geometry as measurements, including its
   ETO_CLIPPED and existing DC clipping. `TextOutW` alone cannot accept
   that flag.
4. **Additional Wine paths**: prefix underlining needs real `GetTextColor`
   plus the existing selected-pen line operations; genuine word-break
   needs `ScriptBreak` (in this Wine build USP10 forwards to GDI32, and the
   pinned implementation uses Unicode break tables). RTL reading needs
   the actual GDI bidirectional path, not just swapping characters or
   forwarding an ignored flag. These are independent of basic fixture
   coverage. Do not expose them as passing based on this test.

Relevant pinned Wine sources: `dlls/user32/text.c` (DrawTextExW and its
line helpers), `dlls/user32/tests/text.c` (the measured CALCRECT, prefix,
tab, and invalid-param behavior), `dlls/gdi32/text.c` (extents and glyph
output), `dlls/usp10/usp10.spec` and
`dlls/gdi32/uniscribe/breaking.c` (word breaks).

The broader future fixture still includes explicit CRLF rows, prefix
width, and tab stop advancement. Neither the single-line port nor those
future assertions imply arbitrary transforms, native Windows system
fonts, or exact Notepad window startup.
