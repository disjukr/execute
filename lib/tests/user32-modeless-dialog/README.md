# Scoped AMD64 modeless child-dialog dependency

This diagnostic builds a separate `user32-modeless-dialog-fixture.dll`.
The exact guest-local PE and attested internal window class authorize
the existing browser-created child HWND and Wine's real 30 bytes of
`DLGWINDOWEXTRA`. `DWLP_MSGRESULT` and `DWLP_USER` use their actual
offsets, with LONG's limited 4-byte update preserving the upper DWORD.
`DWLP_DLGPROC` is a validated executable guest callback, installed only
once by the private constructor; arbitrary replacement is not exposed.

Construction invokes the callback exactly once with real WM_INITDIALOG,
a zero default focus HWND (no templated controls), and the exact caller
parameter. A single-child dialog has no new default tab focus target.
The registered DLGPROC dispatcher follows pinned Wine
`dlls/user32/defdlg.c`: clear DWLP_MSGRESULT before every invocation,
honor the callback's accepted flag independently of the stored result,
return direct results only for designated messages, and never reuse
destroyed HWND state. The scoped WM_NOTIFY transport is the existing
same-owner guest-only path, not a new cross-thread marshaller.

The probe covers foreign thread and non-dialog rejection, normal/zero/
FALSE results, nested shared-slot reentrancy, live/destroyed callbacks
and owner modal adjacency, real browser keyboard and GDI pixels, and
ordinary/disabled/mismatched capability paths. The exact native
`CreateDialogIndirectParamW`, template/designer code, generic
RegisterClassExW extras, full DefDlgProc/tab traversal, modal dialog pump
and COMCTL PropertySheet are not implemented.

```sh
node lib/build.js --with-tests --with-user32-modeless-dialog-fixture /tmp/dialog
ZIG=zig CHROME=chromium node lib/tests/user32-modeless-dialog/check.mjs /tmp/dialog
ZIG=zig CHROME=chromium node lib/tests/user32-modeless-dialog/check.mjs /tmp/dialog --expect-ordinary
ZIG=zig CHROME=chromium node lib/tests/user32-modeless-dialog/check.mjs /tmp/dialog --expect-disabled
ZIG=zig CHROME=chromium node lib/tests/user32-modeless-dialog/check.mjs /tmp/dialog --expect-bad-digest
```
