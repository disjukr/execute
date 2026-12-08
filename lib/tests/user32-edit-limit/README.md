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
