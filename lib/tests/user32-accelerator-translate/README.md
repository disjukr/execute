# Compact AMD64 virtual-key accelerator commands

This probes the limited `TranslateAcceleratorW` route for a live, visible,
enabled Unicode top-level window on the caller's own guest thread.
Expected key/modifier checks and the synchronous `WM_COMMAND` payload follow
the pinned Wine 11.23 `win32u/menu.c` virtual-key handling. The menu probe checks
`WM_INITMENU` and `WM_INITMENUPOPUP` order and changes the selected item's
state inside the popup callback. A disabled command consumes the accelerator
without sending `WM_COMMAND`.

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
disabled menu item, system menu, disabled and hidden windows, stale and
destroying HWNDs, wrong process/thread, character messages, and an invalid
wide `wParam`.

Menus (including their initialization/disabled-state rules), capture/menu
mode, non-virtual accelerators, ANSI and cross-thread dispatch are not
implemented here. A target with a menu cannot enter the ordinary no-menu
callback path. This is not a claim that Notepad's own menu accelerators run.
