# DrawTextExW guest acceptance fixture

This is an opt-in AMD64 PE test, not an implementation or loader redirect.
The fixture eagerly imports the same `USER32!DrawTextExW` entry as the Windows
11 Notepad sample. It registers the repository-authored geometric TrueType
face (including Latin and Korean glyphs), selects it on a real GDI memory
DC, and draws into an actual top-down 32-bit DIB. The runner only supplies
that read-only font file. It does not impersonate USER32, shape text,
measure fonts, or draw pixels.

```sh
node lib/tests/draw-text/build.mjs /tmp/execute-draw-text
node lib/tests/draw-text/check.mjs RUNTIME_BUILD /tmp/execute-draw-text --expect-missing-export
node lib/tests/draw-text/check.mjs RUNTIME_BUILD /tmp/execute-draw-text
```

The red check requires the specific eager missing USER32 import before
the fixture opens its font. The positive check requires exit 42 and a
single real font open/close. It is expected to fail until the guest APIs
below are implemented, and is not wired into the default test runner.

## Positive acceptance

- `DT_CALCRECT` with a selected face: measured single-line Latin/Korean
  width plus caller margins, actual line height, preserved left/top,
  and `uiLengthDrawn`.
- Explicit CRLF advances two measured rows; the wider row sets the resolved
  width. A prefix marker is consumed but does not widen the measured glyph.
  An explicit tab stop uses the selected face's average character width.
- Wrong `DRAWTEXTPARAMS.cbSize`, a null DC and null text fail. The invalid
  parameter block leaves the caller's RECT and length untouched.
- Draw unclipped reference ink, choose a split that has real ink on both
  sides, then compare the clipped raster against those actual pixels.
  `DT_NOCLIP` must omit only the DrawText rectangle, not the existing
  DC region. This does not depend on an assumed glyph outline, font
  antialiasing mode or host CSS renderer.

Fixture exit groups: 1–7 font/DC/DIB setup, 8–13 layout and ABI validation,
14–25 actual rendered ink and clipping, 26 resource release.

## Ordered dependencies at the red baseline

1. **Already present**: `GetTextMetricsW` and total `GetTextExtentPoint32W`
   for explicitly registered selected TrueType faces and MM_TEXT. Existing
   guest DC window/viewport extent getters, region clipping, pen creation,
   line primitives, DIB sections and transparent background mode are real
   but are not substitutes for font painting.
2. **Required even for the layout-only API**: add true `GetGraphicsMode`
   from the DC (with its window/viewport Y-sign semantics); implement
   `GetTextExtentExPointW` total/partial extents and fitting **UTF-16
   positions** from the same supported glyph/run model. Wine uses fit on
   every segment, including CALCRECT-only calls, and the total width must
   be independent of the fit limit. Use `GetTextExtentPointW` as Wine's
   alias of the total API for tabs and prefixes, not a separate measuring
   implementation.
3. **Required for painting**: implement `ExtTextOutW` through the same
   selected face and glyph geometry as measurements. An initial verified
   supported surface must honor `ETO_CLIPPED`, the existing DC clip,
   actual coordinates and background/text state. `TextOutW` is the Wine
   wrapper for `ExtTextOutW` with flags zero; a TextOut-only rendering
   path cannot satisfy DrawTextExW. Any unsupported mode must not silently
   claim matched painting.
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

The fixture does not claim arbitrary transforms, word wrapping, ellipsis,
RTL, native Windows system fonts, or exact Notepad window startup.
