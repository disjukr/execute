# Ordinary Unicode EDIT

Run the end-to-end profile against a current test-enabled build. It compiles and runs the same probe as x64 and x86 guests.

```sh
ZIG=zig CHROME=chromium node lib/tests/user32-edit-production/check.mjs BUILD
```

The guest creates a normal styled child, moves and resizes its surface, and
checks case conversion, a 64,000-unit text round trip, movable buffer replacement, selection, line messages, Unicode
clipboard, undo and read-only mode. The browser checks that Wine Tahoma's
scalable outlines paint on the child canvas, then sends real keyboard events
for an accented character and a multiline edit. A password field with a
partial selection must paint the same pixels as the reference mask. The
probe also verifies that copy and cut leave the clipboard unchanged.

The dialog tests compare `GetDlgItemInt` and `SetDlgItemInt` with values
observed on Windows for signed and unsigned inputs, decimal prefixes,
Unicode digits, overflow and missing children. A custom child verifies the
native text buffer size and the effect of a rejected `WM_SETTEXT` message.

The compact control implements Unicode children, hard-break lines, borrowed
guest fonts, and clipboard operations within the guest session. The wider
Wine control requires Uniscribe for shaping, wrapping and IME notification.
ANSI controls, scrollbar chrome and cross-thread editing
are separate compatibility work.
