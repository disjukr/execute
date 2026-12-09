# Private Unicode packet and input-limit diagnostic

The exact installed COMDLG caller of interest sends
`SendMessageW(edit, EM_LIMITTEXT, 4, 0)` before creating the UpDown
buddy relationship. This separately selected USER32 supplies that
operation and EM_GETLIMITTEXT only on its actual owned Unicode Edit
HWND, not generic SendMessageW. Programmatic WM_SETTEXT still bypasses
the input limit. Reaching the limit via actual WM_CHAR yields one
EN_MAXTEXT to the real parent, without changing the text, moving the
caret or sending EN_UPDATE/EN_CHANGE for that rejection.

This diagnostic doesn't guess letters or digits from Windows VK codes.
An explicit SHA-256 grant authenticates the selected guest USER32 Edit
callback alongside the existing visible-child test flag. The probe maps
the chosen DLL as its explicit guest-local USER32, not as a bundled
fallback library. The browser's
trusted, unmodified, non-repeating printable BMP key supplies its actual
interpreted code unit. The guest Wine queue transports it with native
KEYEVENTF_UNICODE / VK_PACKET. The computed TranslateMessage packet
branch validates and consumes the exact dequeued live HWND/thread
witness once and posts a real WM_CHAR. Focus changes/teardown invalidate
stale witnesses. Other windows keep ordinary VK delivery. No IME,
layout simulation, shortcut translation, selection, paste, native
resource style discovery, general Windows key conversion, or real print
behavior is claimed.

```sh
node lib/build.js --with-tests --with-user32-edit-fixture /tmp/execute-edit-limit
ZIG=zig CHROME=chromium node lib/tests/user32-edit-limit/check.mjs /tmp/execute-edit-limit
ZIG=zig CHROME=chromium node lib/tests/user32-edit-limit/check.mjs /tmp/execute-edit-limit --expect-bad-digest
ZIG=zig CHROME=chromium node lib/tests/user32-edit-limit/check.mjs /tmp/execute-edit-limit --expect-no-edit
```

## Modified text state

The same opt-in, owned Unicode Edit control implements `EM_GETMODIFY`
and `EM_SETMODIFY` through its scoped `SendMessageW` route. Based on Wine
11.23's Edit message handlers, programmatic `WM_SETTEXT` clears the flag,
whereas accepted keyboard insertion or deletion sets it before notifying
the parent. Rejected edits and invalid message parameters leave it intact.
Changing the flag directly does not mutate text or send notifications.

The Chromium fixture checks two independent controls, real keyboard
insertion and deletion, a rejected insertion at the limit, reentrant
queries from the guest parent during notifications, and a programmatic
reset. To test an unmodified opt-in DLL, run the same check with
`--expect-no-modify`; it must fail the guest's first getter check.

## Attested multiline Edit

The same fixture also tests a scoped `ES_MULTILINE` control. Its existing
SHA-attested Unicode Edit atom is required to create that HWND, using
only `WS_CHILD`, optional `WS_VISIBLE`, and `ES_MULTILINE`. The broker
accepts the numeric atom, not a class-name string, and the Wine server
checks the live same-thread parent chain and actual window class.

The control stores explicit CRLF pairs within its 256-unit backing
array. Programmatic multiline `WM_SETTEXT` clears modified state without
parent text-change notifications, following the pinned Wine implementation.
The fixture's established raw unmodified Return route inserts a CRLF
as one edit, Left/Right and Delete/Backspace move or delete over it as a
pair, and Home/End work within the current line. The paint path submits
each line at the selected guest font's height. The browser sends real
Return, Home, Backspace, and a trusted printable key; the authored
AMD64 guest checks exact UTF-16 text and modify state, and the browser
checks pixels before, during, and after showing two separate rows.

```sh
ZIG=zig CHROME=chromium node lib/tests/user32-edit-limit/check.mjs /tmp/execute-edit-limit --multiline
ZIG=zig CHROME=chromium node lib/tests/user32-edit-limit/check.mjs /tmp/execute-edit-limit --expect-multiline-rejected
ZIG=zig CHROME=chromium node lib/tests/user32-edit-limit/check.mjs /tmp/execute-edit-limit --expect-multiline-disabled
```

The positive fixture also rejects a direct request with another registered
atom and creation with unapproved style bits. No general keyboard
translation, lone newline normalization, word wrap, scrolling, selection,
IME, native Notepad, or stock Edit support is claimed.

### Vertical caret navigation

```sh
ZIG=zig CHROME=chromium node lib/tests/user32-edit-limit/check.mjs /tmp/execute-edit-limit --multiline-navigation
```

Unmodified Up and Down use the nearest rendered insertion point in the
adjacent explicit line, using the selected guest font. As in the pinned
Wine code, every step starts from the current x; a short intervening line
clamps it rather than remembering an earlier preferred x. The guest test
types after navigation to verify the actual insertion point in both
directions and on unequal glyph widths. Home and End and subsequent
physical character input use the same text state. Vertical navigation
alone leaves the text, modify bit, and parent edit notifications intact.
Unsupported font metrics are not replaced by guessed column widths.
`--expect-no-navigation` runs the same physical arrows against the older
multiline overlay and expects insertion to remain on the first line.


### Explicit line queries

```sh
ZIG=zig CHROME=chromium node lib/tests/user32-edit-limit/check.mjs /tmp/execute-edit-limit --multiline-lines
```

The scoped scalar `SendMessageW` route now accepts `EM_GETLINECOUNT`
and `EM_LINEINDEX` only for live same-thread multiline fixture controls.
An empty control contains one line; trailing CRLF adds an empty line,
and line starts count UTF-16 units, including both units of CRLF and
of any supplementary character. `EM_LINEINDEX(-1)` reports the current
collapsed caret's line start; valid nonnegative indices outside the
line count return -1. Other negative encodings and nonzero unused
parameters are rejected rather than extending the diagnostic contract.
The queries do not mutate text, dirty state or parent notifications.
They do not handle soft wrapping, general Edit classes or Rich Edit.
The test uses trusted End/Right and Backspace to verify caret-relative
indices and removal of a trailing blank after real input.

### Close decisions driven by the Edit modify bit

```sh
ZIG=zig CHROME=chromium node lib/tests/user32-edit-limit/check.mjs /tmp/execute-edit-limit --multiline-clean-close
ZIG=zig CHROME=chromium node lib/tests/user32-edit-limit/check.mjs /tmp/execute-edit-limit --multiline-dirty-close
```

These keyboard-only scenes use an undecorated parent, so there is no
caption button. Trusted F4 is the authored guest's close command; it
uses the existing same-thread `GUI_CLOSE` operation to enqueue `WM_CLOSE`.
The parent receives it through the normal message loop, queries the real
child with `EM_GETMODIFY`, and destroys a
clean window. After trusted typing, the guest's authored policy first
cancels close, preserving the same root, child, dirty text, and visible
paint. Trusted F2 explicitly selects discard for the next F4.
On successful close, the parent receives `WM_DESTROY`, the loop receives
`WM_QUIT`, and the browser removes the window and child. F2 is only the
fixture's choice mechanism; no dialog, file save, installed Notepad, or
new host capability is tested or required.

### Physical caption close and client clipping

```sh
ZIG=zig CHROME=chromium node lib/tests/user32-edit-limit/check.mjs /tmp/execute-edit-limit --multiline-caption-clean-close
ZIG=zig CHROME=chromium node lib/tests/user32-edit-limit/check.mjs /tmp/execute-edit-limit --multiline-caption-dirty-close
```

Only the digest-attested, visible Unicode multiline Edit may be a
direct child of a same-thread, unowned top-level popup styled exactly
`WS_POPUP | WS_VISIBLE | WS_CAPTION | WS_SYSMENU`, with no extended
styles, sizing frame, or menu. The parent must have the existing
34-pixel caption inset and no other client inset. Ordinary window
creation, generic children, child pointer input and the normal browser
close handler do not change.

These scenes assert the guest window/client rectangles and origins, and
compare browser child positioning relative to the client canvas (not
CSS window borders). The child extends above, below and to the right
of the client. Even where an unclipped child would overlap the caption,
the actual Close button is the hit target; both scenes physically click
it. The dirty scene verifies text and paint survive the first close
request, then uses trusted F2 before a second physical click. The older
server (`--expect-multiline-caption-old`), disabled visible-child option
(`--expect-multiline-caption-disabled`) and wrong digest
(`--expect-multiline-caption-bad-digest`) reject the decorated child.
The clean scene also rejects a generic child, single-line Edit, extra
child styles, and framed, extended-style or owned parents. This is not
coverage for dynamic menus, resizing/maximizing, mixed DPI, native
Windows controls, or installed Notepad.
