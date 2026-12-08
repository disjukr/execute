# Private owner-modal prerequisite

This is explicitly not DialogBox, EndDialog, EnableWindow, TaskDialog or
PropertySheet. Opt in to the capacity with both a separately built
USER32 and the browser process-group diagnostic property. It supports a
live exact Unicode same-thread top-level HWND owner and an existing
hidden owned WS_POPUP on the same guest desktop. The owner must be
foreground-active and enabled with actual focused guest state; active
capture/menu paths are refused. One active popup per owner allows a
bounded stack of nested direct-owner scopes.

The Wine server tracks the real owner link, temporarily sets WS_DISABLED,
and transfers the actual active/focus queue state. Input sent to disabled
owners and their children cannot enter the modal interaction. Only the
tracked pair changes eligibility. DestroyWindow on a modal releases its
owner, recovering the still-live focused descendant or the owner as
fallback; destroying an owner retires its tracked modal descendants
before its own destruction callbacks. Raw server retirement unlinks any
remaining state and never restores a dying or already-disabled owner.
The private route uses genuine queued WM_ENABLE/WM_ACTIVATE/focus events,
not exact synchronous native dialog order or Windows accessibility events.
There is no host UI, generic guest popup policy, or global window disable.

```sh
node lib/build.js --with-tests --with-user32-owner-modal-fixture /tmp/execute-owner-modal
ZIG=zig CHROME=chromium node lib/tests/user32-owner-modal/check.mjs /tmp/execute-owner-modal
ZIG=zig CHROME=chromium node lib/tests/user32-owner-modal/check.mjs /tmp/execute-owner-modal --expect-disabled
ZIG=zig CHROME=chromium node lib/tests/user32-owner-modal/check.mjs /tmp/execute-owner-modal --expect-no-modal
```

The real AMD64 fixture checks stale/truncated handles, other-thread
requests, already-disabled owners, unrelated windows, sibling entry
rejection, physical Chrome pointer/key delivery to an actual topmost
canvas (not synthetic guest input), exact saved child focus, fallback
when that child no longer exists, and nested/owner destruction order.
