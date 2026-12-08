# Opt-in compact owner-modal warning fixture

This source-only experiment is not a production COMCTL export set. The harness
maps its private AMD64 `comctl32.dll` and the explicit
`user32-owner-modal-fixture.dll` for the authored process only. It does not
register a DLL by default, bind `TaskDialogInternal`, or fix/execute the native
Shell #2000 or Windows Notepad path. It does not invoke a native host UI.

Build the already-verified GUI91 owner-modal runtime (see
`lib/tests/user32-owner-modal/README.md`). Then in this directory, with the
matching pinned Wine source and Zig/Chromium:

```sh
ZIG=/path/to/zig CHROME=/path/to/chromium node check.mjs RUNTIME PINNED_WINE
# Three deliberately failing provider configurations, each asserted:
ZIG=/path/to/zig CHROME=/path/to/chromium node check.mjs RUNTIME PINNED_WINE --expect-no-modal
ZIG=/path/to/zig CHROME=/path/to/chromium node check.mjs RUNTIME PINNED_WINE --expect-disabled
ZIG=/path/to/zig CHROME=/path/to/chromium node check.mjs RUNTIME PINNED_WINE --expect-raw-font-rejected
```

The real guest paints an owned HWND/DC using ordinary GDI, enters the actual
owner-modal state, and runs a synchronous guest message pump. Chromium checks
opaque color samples of the warning icon and panel and actual text pixels,
blocks an underlying owner click, rejects a mismatched mouse-down/up, then
physically clicks OK and Close in two independently created windows. Only real
callbacks return IDOK and IDCANCEL; both restores prove the original enabled
owner, active window, and exact saved child focus, and no canvases remain.

Asset provenance: pinned Wine `dlls/user32/resources/oic_bang.ico` is chosen
by the 32x32 BGRA frame’s actual directory/DIB headers. RGB channels composite
against an opaque panel via the art's own straight alpha; the legacy AND mask
is not used for this modern-alpha frame. Layout is authored at fixed pixel
size from the pinned Wine
`dlls/comctl32_v6/taskdialog.c` warning resource and DU sizes, not a claim of
full Wine or native themed appearance. Pinned `fonts/tahoma.ttf` is Wine
Tahoma; `tahoma.sfd` carries the Larry Snyder/Bitstream Vera origin notice.
Compact GDI deliberately rejects the unmodified font due to VDMX and EBLC
strike tables. In the temporary test build only, the script removes those
tables and their paired bitmap companions EBDT/BDF, preserving the actual
scalable glyf, loca, cmap, hmtx, name and metrics bytes and updating standard
SFNT checksums. Neither input file nor any derived font, generated resource,
PE or binary is altered in or committed to the repository.

The private contract is one single-line title and body in the measured
Latin-1/simple-outline subset, IDOK only, warning icon, and opt-in close.
Foreign or unsupported modal state fails using the existing GUI91 guard.
Hyperlinks, callbacks, custom buttons/radios, instruction/expansion/footer,
application-supplied icons, wrapping, theming, keyboard/default button
handling and general cross-thread/native TaskDialog ABI are not provided.
Authored test pointers must be real readable in-process guest arguments.
