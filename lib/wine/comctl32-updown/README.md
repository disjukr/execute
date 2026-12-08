# Horizontal UpDown compatibility diagnostic

This standalone source slice implements ordinal #16, ordinary named
CreateUpDownControl at the same address, and InitCommonControlsEx only
for ICC_UPDOWN_CLASS. It registers the real Unicode `msctls_updown32`
class and keeps type-owned per-HWND state scoped to the owning thread.
It implements the four scalar 16-bit UDM range and position operations;
range endpoints and packed values follow the pinned Wine legacy ABI.
When no buddy is present, UDM_GETPOS carries the pinned high-word read
error while still returning the stored, bounded position.

This is a specific, opt-in guest profile, not a default COMCTL candidate.
An owned child and its real parent, WS_CHILD with UDS_HORZ and optionally
WS_VISIBLE, and the separately built scoped USER32 provider are required.
No buddy, vertical, wrap, hot tracking, activation, capture, keyboard,
auto-repeat, timers, general sent messages, pointer UDM or native theme
loading are provided. The browser-specific unthemed scanline arrows share
the same half geometry as hit testing; they don't claim native pixel
parity. Left and right clicks send real UDN_DELTAPOS and allow the parent
callback to replace the delta or veto it, then send SB_THUMBPOSITION to
the same parent even after a veto. The explicit synchronous route only
admits the typed class and owner. A callback that closes or replaces the
control must not leave usable or resurrected state.

```sh
ZIG=zig node lib/wine/comctl32-updown/build.mjs /tmp/updown
CHROME=chromium node lib/wine/comctl32-updown/check.mjs /tmp/runtime /tmp/updown --expect-no-send
CHROME=chromium node lib/wine/comctl32-updown/check.mjs /tmp/runtime /tmp/updown --expect-no-child
CHROME=chromium node lib/wine/comctl32-updown/check.mjs /tmp/runtime /tmp/updown \
  /tmp/runtime/assets/user32-updown-fixture.dll
```

The matching runtime is built with
`node lib/build.js --with-tests --with-user32-updown-fixture OUTPUT`.
The notify-only negative requires that separately emitted USER variant
in its runtime. The checker passes the exact SHA-256 of the authored
COMCTL, not the name by itself. The interactive acceptance uses browser
CDP mouse events targeting actual child-canvas coordinates, real guest
UDM SendMessage and parent callbacks, exact authored arrow pixels,
accepted delta change, veto, middle-column no-op, and parent teardown.
A compiled binary or a failure on ordinary USER32 alone is not a positive
interactive proof.

The acceptance parent handles its own ordinary queued WM_PAINT with
BeginPaint/FillRect/EndPaint so it does not stay dirty ahead of the child.
The child also paints through its naturally queued Win32 message. No
injected child paint, timeout animation, or DOM-drawn arrow is involved.

The distinct composed `--updown` PE includes the real UpDown leaves and
existing compact image-list, array, string, property-page and subclass
implementation objects. The #341 export is intentionally absent in
this mode. Its 27/30 regular COMDLG import bindings are static coverage,
not a proof of a completed native dialog or the full ICC flag set.
The same runtime guest checks actual Shell #71 borrowed lists and
retirement, then receives UpDown notifications through a real parent
subclass from the same loaded COMCTL32 module.

```sh
ZIG=zig node lib/wine/comctl32-capsule/build.mjs /tmp/comctl-updown.dll --updown
node lib/wine/comctl32-capsule/coverage.mjs /tmp/comctl-updown.dll --updown
ZIG=zig node lib/wine/comctl32-updown/build.mjs /tmp/updown-composed --composed
CHROME=chromium node lib/wine/comctl32-updown/check.mjs /tmp/runtime /tmp/updown-composed \
  /tmp/runtime/assets/user32-updown-fixture.dll /tmp/comctl-updown.dll /tmp/opted-shell32.dll
```

A further explicitly separate `--updown-notify` PE includes ordinal
#341 only through the same typed UpDown USER route. The authored guest
imports #341 by ordinal and sends an exact NMUPDOWN with the real
attested child, its nonzero control ID, and actual parent. The original
payload reaches the real parent subclass, which mutates the delta and
returns a full-width veto value. Calls with absent source or unexpected
notification code don't enter the callback. The old USER32 without
SendMessageW still rejects the composed imports before guest entry.

The static eager binding count is 28/30 regular native COMDLG imports
and 2/2 direct Notepad COMCTL imports; PropertySheetW and CreateToolbarEx
are missing. This route does not support general or top-level #341
semantics, does not combine with the separate notify-alpha fixture,
and establishes no installed Notepad compatibility.

```sh
ZIG=zig node lib/wine/comctl32-capsule/build.mjs /tmp/comctl-updown-notify.dll --updown-notify
node lib/wine/comctl32-capsule/coverage.mjs /tmp/comctl-updown-notify.dll --updown-notify
ZIG=zig node lib/wine/comctl32-updown/build.mjs /tmp/updown-typed-notify --composed-notify
CHROME=chromium node lib/wine/comctl32-updown/check.mjs /tmp/runtime /tmp/updown-typed-notify \
  /tmp/runtime/assets/user32-updown-fixture.dll /tmp/comctl-updown-notify.dll /tmp/opted-shell32.dll
```
