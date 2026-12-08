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

## Ordinal #71 opt-in diagnostic

```sh
node lib/wine/shell-associations/build.js /tmp/execute-shell71 --storage-recent --image-lists
CHROME=/path/to/chromium node lib/wine/shell-image-lists/check-pair.mjs \
  /tmp/execute-runtime /tmp/execute-shell71 /tmp/verified-shell71-comctl-companions
```

No default exports or module search change. Omit the manifest-hashed COMCTL
Alpha Draw test bundle for the absent-provider and unchanged-default tests.
Use the matched guest Wasm runtime, pinned Wine GDI/Win32u/NTDLL and the
limited private COMCTL test PE companions only, never an installed app overlay.

The opt-in Shell uses an already mapped guest COMCTL module. It seeds
Wine's two document aliases into a pair of occupied 16/32 lists through the
private scalar-packet API, verifies both sizes and counts, then publishes
borrowed large/small handles together. Missing or busy providers fail
without partial output. Lists live through guest process end; there is
no loader path to unload a borrowed module in this diagnostic runtime.
The explicitly quiescent, owner-thread-only fixture retire call leaves
independently acquired IImageList references valid.

The AMD64 test uses true ordinal binding and ordinary ImageList_Draw.
Independent composited FNV-1a on fixed opaque A255 BGRA (both alias
indices): 16px `a79bdc4ae77aaef1`, 32px `83e5db2523a59156`.
The test also checks partial alpha where AND is set, out-of-range draw,
output aliases, borrowed Destroy denial, separate COM ownership and no
post-retirement revival. This is not a full Shell icon cache or COMCTL
implementation. In particular the small COMCTL does not cover the native
common dialog's eager imports or Notepad's #410/#413. Do not install or
use its trap-only test peers for a live Notepad run.
