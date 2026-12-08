# Compact AMD64 USER32 accelerator tables

This fixture imports `CreateAcceleratorTableW`, `CopyAcceleratorTableW` and
`DestroyAcceleratorTable` from the compact guest image and drives actual PE
calls. The table lifecycle follows the pinned Wine 11.23 `win32u/menu.c`
create/copy/destroy paths, with process-owned opaque guest cookies instead of
exposing another host handle. The
[Win32 contract](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-createacceleratortablew)
bounds the input at 1–32,767 entries.

```sh
node lib/tests/user32-accelerators/build.mjs /tmp/execute-accelerator-fixture
node lib/tests/user32-accelerators/check.mjs BUILD /tmp/execute-accelerator-fixture
CHROME=google-chrome node lib/tests/user32-accelerators/check-browser.mjs BUILD /tmp/execute-accelerator-fixture
```

Tests cover count validation and boundaries, duplicate keys and wide characters,
source/copy independence, resource flag masking, output bounds and padding,
invalid object types, and destroyed and non-recycled cookies. The browser test
also runs a peer guest thread and creates a child guest process with its own
first table; a parent cookie cannot resolve against the child's live table.
Passing `--expect-missing-export` to the Node check verifies the eager failure
on an earlier compact USER32.

This does not implement resource loading, ANSI table variants, or
`TranslateAcceleratorW`: translation also requires matching input-queue
modifier states and Wine's guest menu initialization and synchronous command
delivery. No full Wine overlay, host shortcuts, or event forwarding are
enabled by this test.
