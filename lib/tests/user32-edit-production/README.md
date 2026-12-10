# Ordinary Unicode EDIT

Run the end-to-end profile against a current test-enabled build.

```sh
ZIG=zig CHROME=chromium node lib/tests/user32-edit-production/check.mjs BUILD
```

The guest creates a normal styled child, moves and resizes its surface, and
checks a 64,000-unit text round trip, selection, line messages, Unicode
clipboard, undo and read-only mode. The browser checks that Wine Tahoma's
scalable outlines paint on the child canvas, then sends real keyboard events
for an accented character and a multiline edit.

The compact control implements Unicode children, hard-break lines, borrowed
guest fonts, and clipboard operations within the guest session. The wider
Wine control requires Uniscribe for shaping, wrapping and IME notification.
ANSI controls, password fields, scrollbar chrome and cross-thread editing
are separate compatibility work.
