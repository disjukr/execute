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
ZIG=/path/to/zig CHROME=/path/to/chromium node check.mjs RUNTIME PINNED_WINE --with-link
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
The explicit optional hyperlink flag permits plain text or one canonical
`<a href="...">label</a>` with literal surrounding text and a proper guest
callback supplied. It rejects malformed or multiple links, attributes/entities,
unquoted or single-quoted targets, whitespace-only labels, unsupported
characters, and over-limit strings. Link geometry uses cumulative real GDI
glyph widths. Mouse-down/up inside the same visible underlined link activates
it. Tab marks it with a visible focus border, and Enter on that focused link
activates once on release despite repeat keydown. Generic dialog navigation,
Escape/default-button keys, multiple focusable controls, full Unicode, and
full SysLink/markup behavior are not provided.

The only callback is synchronous
`callback(hwnd, TDN_HYPERLINK_CLICKED, 0, url, callbackData)` where `3` is the
notification code and `url` is a const, NUL-terminated guest-wide copied
string valid for the duration of that callback. No URL is interpreted or
opened by this provider. The additional physical Chromium fixture proves
mouse and keyboard callbacks, no callback on an unfocused/mismatched press,
retained copied URL with µ after caller input mutation, same live HWND and
full callback data, failed reentrant open, continued owner-modal state after
both callbacks, and exact saved child focus restoration after subsequent OK.
It also opens a plain-body modal with the hyperlink flag and verifies that
this emits no hyperlink callback. The authored target is an inert test scheme.

Foreign or unsupported modal state fails using the existing GUI91 guard.
General callbacks, custom buttons/radios, instruction/expansion/footer,
application-supplied icons, wrapping, theming, and general cross-thread/native
TaskDialog ABI are not provided. Authored test pointers must be real readable
in-process guest arguments. No default binding, host/network forwarding,
Shell URL policy or claim on native Shell ordinal #2000.

## Explicit documented AMD64 TaskDialogIndirect ABI

The `--with-indirect` build adds only the named `TaskDialogIndirect` export
to this fixture DLL. This is not a default package/provider or a broad
COMCTL32 replacement. `--expect-no-indirect` links a real probe against that
name and asserts the export is absent in the unchanged profile.

```sh
ZIG=/path/to/zig CHROME=/path/to/chromium node check.mjs RUNTIME PINNED_WINE --with-indirect
ZIG=/path/to/zig CHROME=/path/to/chromium node check.mjs RUNTIME PINNED_WINE --expect-no-indirect
```

The four-argument HRESULT call uses the SDK's packed AMD64 TASKDIALOGCONFIG
(size 0xa0; HWND at 0x04, callback 0x8c, callback data 0x94, width 0x9c).
This profile requires a live same-thread Unicode top-level active enabled
visible owner and the exact opt-in GUI91 admission/restore policy. It accepts
only this fixture's single OK warning, optional cancellation, optional
canonical hyperlink, valid callback and documented lifecycle notifications.
Constructed and created callbacks see the real, not-yet-visible HWND. Button
click callbacks receive the actual button ID, and only S_FALSE vetoes. A
destroy notification carries the same HWND after it really retires. The
AMD64 physical witness checks hidden/liveness transitions, that an S_FALSE
veto does not close or change the result fields, mouse-close with all three
outputs NULL, real Escape cancellation, exact output widths, and focus
restoration. It also checks invalid size and child owner plus unsupported
timer and verification paths without opening the modal. Optional outputs are
written after actual closure; if provided, the selected radio ID and
verification value are zero/FALSE because this profile never creates either
control. On failure pnButton is zero and the other outputs remain unchanged.
The public fixture starts keyboard Enter on OK unless the link is selected;
Alt-F4, arbitrary keyboard focus routing, runtime task-dialog messages,
general system resource/title defaults and unsupported options are not
verified or claimed. Callback calls must provide real borrowed guest
pointers, not arbitrary invalid pointer values.

The ABI and callback contract follow
[Microsoft's TaskDialogIndirect reference](https://learn.microsoft.com/en-us/windows/win32/api/commctrl/nf-commctrl-taskdialogindirect),
[the callback and S_FALSE veto](https://learn.microsoft.com/en-us/windows/win32/controls/tdn-button-clicked),
and [hidden construction](https://learn.microsoft.com/en-us/windows/win32/controls/tdn-dialog-constructed)
and [retired HWND](https://learn.microsoft.com/en-us/windows/win32/controls/tdn-destroyed)
notifications. Pinned Wine's `dlls/comctl32_v6/taskdialog.c` provides
construction order and mode context; its WM_DESTROY timing and exact S_OK
check differ from the public contract above. This source does not infer a
native binary ordinal from the Wine spec.

Native Shell ordinal #2000 is not bound. The observed native named
`TaskDialogInternal` ingress takes a TASKDIALOGCONFIG pointer, EDX=1 and
three zero arguments; the semantics of non-pointer argument 2 and the
additional final argument are not established. The documented four-pointer
public ABI cannot be substituted for that call, and no alias or ShellExecute
policy is exported here. This proves authored guest behavior only.
