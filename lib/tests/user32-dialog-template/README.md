# Bounded standard AMD64 dialog template witness

This is a private, explicit follow-on to the `user32-modeless-dialog-fixture.dll`
probe. It is not a public `CreateDialogIndirectParamW` implementation and does
not implement `PropertySheetW`, modal pumping, resource-backed icons, default
buttons, standard Edit/Button controls, or native dialogs.

`ExecuteCreateOwnedDialogTemplateFixture` takes a same-owner parent, an aligned
standard `DLGTEMPLATE` address and exact byte length, a borrowed real guest
layout `HFONT`, the guest `DLGPROC`, and its parameter. The process copies up to
1,024 validated guest bytes before parsing or touching the window tree. The
supported shape is one owned undecorated child dialog with no menu, resource
class, or embedded font and one pre-registered Unicode `ExecuteTemplatePageControl`
with real `WS_TABSTOP`, `WS_EX_NOPARENTNOTIFY`, and a nonzero control ID.
The existing attested GUI94 provider must be selected; no existing ordinary
child request can use this shape. The diagnostics explicitly select their\nguest-local USER32 through dllSearch.filesystemFirst; normal DLL loading\nkeeps the bundled USER32 and does not consult the provider for it.

The borrowed font must be realized by guest GDI. DLU scaling measures the
same 52 characters as pinned Wine `win32u/sysparams.c` and uses its average
advance and measured height. A missing stock face is not replaced by invented
units. The provider creates the actual child before `WM_INITDIALOG`, supplies
its HWND as the focus candidate, then recomputes the candidate before the
callback-requested default focus and final visibility. Creation failure and
reentrant destruction do not leave the page or its child alive.

The probe's registered child uses an authored WndProc and painter. Its low-level
`PSHNOTIFY` witness exercises the genuine same-owner `WM_NOTIFY` transport
and existing `DWLP_MSGRESULT`, verifying that accepting two messages can still
produce `PSNRET_INVALID` followed by `PSNRET_NOERROR`; no COMCTL page lifecycle
is being implied. Chromium verifies live surface dimensions and pixel values,
real F8 input to the focused control, and owner destruction via F9. The three
negative runs prove ordinary, disabled, and mismatched attestation behavior.

```sh
cc -std=c11 -Wall -Wextra -Werror parser.c -o /tmp/dialog-parser
/tmp/dialog-parser
# Optional: regenerate the authored test font with Python fontTools.
python3 build-font.py

# From the Execute repository root:
node lib/build.js --with-tests --with-user32-modeless-dialog-fixture /tmp/dialog
ZIG=zig CHROME=chromium node lib/tests/user32-dialog-template/check.mjs /tmp/dialog
ZIG=zig CHROME=chromium node lib/tests/user32-dialog-template/check.mjs /tmp/dialog --expect-ordinary
ZIG=zig CHROME=chromium node lib/tests/user32-dialog-template/check.mjs /tmp/dialog --expect-disabled
ZIG=zig CHROME=chromium node lib/tests/user32-dialog-template/check.mjs /tmp/dialog --expect-bad-digest
```
