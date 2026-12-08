# Pinned Shell image-list source prerequisite

The standalone AMD64 decoder diagnostic reads the pinned Wine
`dlls/shell32/resources/document.ico` (`IDI_SHELL_FILE`) by SHA-256.
Nothing here is included in the ordinary Shell build.

```sh
node lib/wine/shell-image-lists/check.mjs /tmp/execute-runtime
```

Only exact 16×16 and 32×32 32-bpp BI_RGB ICO DIBs with 40-byte info
headers, doubled positive height and full DWORD-padded 1-bpp AND masks
are admitted. The decoder returns tight top-down BGRA with the one
premultiplication `(channel * alpha + 127) / 255` and independent
top-down packed AND rows. It does not apply that mask to the successful
modern alpha path. The fixture verifies all output bytes plus malformed
input preservation. Palette/PNG, resampling and alpha-absent icons
are outside scope.
