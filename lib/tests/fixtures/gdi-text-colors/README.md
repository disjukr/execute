# Compact GDI text colors

Run the authored AMD64 PE probe against an existing browser-runtime build:

```sh
node lib/tests/fixtures/gdi-text-colors/check.mjs BUILD BUILD/assets/gdi32.dll
```

`ZIG` and `CHROME` optionally override the Zig and Chromium commands. Run the
same command with the old compact DLL path and `--expect-missing` to verify
that the old DLL cannot bind the color imports. The probe supplies only the
repository's authored test font and generated guest PE, not installed software.

The probe verifies the pinned Wine getter/setter contract for regular compact
DCs: defaults, per-DC isolation, previous colors, untruncated COLORREF values,
preserved LastError on success, and the different invalid-handle returns of
`GetTextColor` (zero) and `GetBkColor` (`CLR_INVALID`). It verifies real 32-bit
DIB pixels and GetPixel results for glyph ink, transparent and opaque text
cells, and ETO_OPAQUE fills while the DC is transparent. It does not exercise
palette realization, metafile recording, or installed Windows applications.
