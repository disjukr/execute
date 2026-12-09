# Opt-in compact GDI: translated TrueType outlines

From the repository root on a POSIX test host with Zig, Node and Chromium:

```sh
node lib/tests/fixtures/gdi-composite-outline/build-gdi.mjs /tmp/execute-gdi-composite
node lib/tests/fixtures/gdi-composite-outline/check.mjs WEB_BUILD /tmp/execute-gdi-composite
```

Use an ordinary runtime build from the same source; `check.mjs` compares its
GDI bytes with the new default image, ignoring only the PE linker timestamp.
`ZIG` and `CHROME` can select local tool executables. The optional second
argument to `build-gdi.mjs` selects the checkout of the pinned Wine source.
The original generated font is checked in for reproducibility; `make-font.py`
regenerates it using Python fontTools.

The fixture builds a separate AMD64 compact `gdi32.dll` with a private build
flag and explicitly supplies it to a fresh guest. It checks signed byte and
word offsets against independently authored flattened outlines, compares
GetPixel with actual DIB bytes, checks clipping and paints a Chromium window
with exact RGBA assertions. An ordinary well-formed scaled composite is
intentionally outside the supported subset: a failed draw may not paint the
preceding glyph or an explicit opaque rectangle. The unchanged stock image
also refuses the translated composite and leaves the DIB intact.

Only XY translations of up to 16 simple components and up to 4096 emitted
edges per composite are in scope. Nested components, transforms, point
attachments, grid fitting, hint programs, and other optional component
flags are not supported. This does not change default GDI, claim full
TrueType compatibility, or exercise an installed application.
