# Opt-in Unicode Edit child

Build and run the AMD64 test-only library with a COOP/COEP Chromium driver:

```sh
node lib/build.js --with-tests --with-user32-edit-fixture /tmp/execute-edit
ZIG=zig CHROME=chromium node lib/tests/user32-edit/check.mjs /tmp/execute-edit
ZIG=zig CHROME=chromium node lib/tests/user32-edit/check.mjs /tmp/execute-edit --expect-no-edit
ZIG=zig CHROME=chromium node lib/tests/user32-edit/check.mjs /tmp/execute-edit --expect-disabled
```

This explicitly selected asset and the existing visible-child runtime
opt-in are both required. Two ordinary CreateWindowExW calls register
and reach the genuine scoped guest Edit window procedure, not an HTML
control. The diagnostic checks private UTF-16 state, bounded output,
actual queued WM_PAINT/EndPaint with a caller-owned guest font, real
focus and WM_COMMAND notifications to the verified same-thread Unicode
parent, and parent reentrant destruction. Trusted browser keys move the
logical insertion point and delete characters through the Wine queue;
the test verifies two independent canvas surfaces and changed glyphs.
It tests WM_SETFONT with an actual WndProc call because the opt-in
asset intentionally does not implement generic SendMessageW. The separate
SHA-gated Edit limit path does not accept WM_SETFONT through that route.

The test-only profile is left-aligned, normal undecorated Unicode
WS_CHILD with optional WS_VISIBLE, no custom extended styles, and
bounded single-line text. It accepts focused unmodified keyboard
navigation/deletion only. No system font fallback, native/themed
appearance, rendered caret, selection, translated printable keyboard,
IME, multiline, native host UI, buddy pairing, or SetWindowPos.
Do not count this fixture as the ordinary Windows Edit class being
available or as native COMDLG running.
