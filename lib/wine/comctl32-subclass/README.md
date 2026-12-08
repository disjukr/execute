# COMCTL32 guest window subclass diagnostic

This module is not in the default build. It adapts the pinned Wine Unicode
subclass chain to actual local guest USER windows. Named exports and exact
ordinals are SetWindowSubclass (#410), RemoveWindowSubclass (#412) and
DefSubclassProc (#413). The PE fixture verifies its imports really use those
ordinals. Nonowner PID/TID or stale HWNDs fail. Each owned window captures
its current WndProc, installs its own actual dispatcher, and restores only
its own procedure. Recursive messages have independent cursors. Entries
removed inside a callback are skipped immediately but reclaimed only after
the active call stack unwinds, including destruction.

```sh
ZIG=zig CHROME=chromium node lib/wine/comctl32-subclass/check.mjs /tmp/execute-tests
```

Use a runtime with same-owner 64-bit `GWLP_WNDPROC` get/set support. For
the prior runtime add `--expect-no-wndproc`: the test must first create actual
guest browser HWNDs and establish the correct owning PID/TID, then fail
exactly at the unserved WndProc lookup. This is not generic HWND foreign
subclassing, ANSI thunking, arbitrary COMCTL controls, a replacement Windows
COMCTL, or a production module route.
