# Compact AMD64 accelerator commands

This probes the limited `TranslateAcceleratorW` route for a live, visible,
enabled Unicode top-level window on the caller's own guest thread.
Expected key/modifier checks and the synchronous `WM_COMMAND` payload follow
the pinned Wine 11.23 `win32u/menu.c` virtual-key handling. The menu probe checks
`WM_INITMENU` and `WM_INITMENUPOPUP` order and changes the selected item's
state inside the popup callback. A disabled command consumes the accelerator
without sending `WM_COMMAND`. A matching key with no menu item still
sends `WM_COMMAND` on a frame with a menu bar or only a system menu.
The fixture tests `SC_CLOSE` via `WM_SYSCOMMAND`, disables it, and verifies
that the next invocation is consumed. It also exercises character and
Alt accelerators, including the extended-key exclusion.

```sh
node lib/tests/user32-accelerator-translate/build.mjs /tmp/execute-accelerator-translate-fixture
node lib/tests/user32-accelerator-translate/check.mjs BUILD /tmp/execute-accelerator-translate-fixture
CHROME=google-chrome node lib/tests/user32-accelerator-translate/check-browser.mjs BUILD /tmp/execute-accelerator-translate-fixture
```

Node executes the PE and checks invalid HWNDs, or the earlier build's eager
missing USER32 export with `--expect-missing-export`. Headless Chromium
activates the fixture window and uses CDP keyboard events through the real
browser display, Wine server queue and AMD64 process worker. The guest checks
modifier state and message type, exact modifier combinations, key-up
nonmatches, first-entry precedence and synchronous delivery. Its callback
destroys the source table and window. The negative cases include a live
disabled menu item, disabled and hidden windows, stale and
destroying HWNDs, wrong process/thread, unmatched characters, and an invalid
wide `wParam`.

Capture and active menu mode, ANSI windows and cross-thread dispatch remain
outside the supported path.
