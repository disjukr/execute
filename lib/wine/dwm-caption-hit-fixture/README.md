# Opt-in DWM caption hit testing

The pinned Wine `DwmDefWindowProc` is an unhandled stub. This test-only
`dwmapi.dll` instead handles the caption-button portion of
[WM_NCHITTEST](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-nchittest)
when a real, visible browser-backed frame has an actual control at the
signed guest screen coordinate. It reports maximize, close or minimize
only when the existing browser chrome actually provides the control. The
browser's current LTR/RTL arrangement and native DOM hit target, not a
hardcoded title-bar rectangle, determine the answer.

The private broker binds the request to a live owner thread, same PID and
desktop, checks guest geometry, and revalidates after the browser response.
Hidden, disabled, cloaked, destroying, stale, foreign and fabricated HWNDs
are unhandled; a different desktop or a mismatched actual layout origin
also fails. This slice deliberately does not serve maximized, moving or
scaled geometry, generate non-client messages, manage hover/capture, or
act as a native DWM provider. The existing browser close button dispatches
its normal genuine guest WM_CLOSE; the fixture does not synthesize clicks
or add caption controls. Unhandled cases leave the entire LRESULT
untouched.

Build a regular tested runtime from this source and the extra diagnostic
PE. The browser separately enables the isolated broker scope; ordinary
`dwmapi.dll` remains untouched.

```sh
node lib/build.js --with-tests /tmp/execute-runtime
ZIG=/path/to/zig node lib/wine/dwm-caption-hit-fixture/build.mjs /tmp/dwm-pe /path/to/pinned/wine
CHROME=/path/to/chromium node lib/wine/dwm-caption-hit-fixture/check.mjs /tmp/execute-runtime /tmp/dwm-pe
CHROME=/path/to/chromium node lib/wine/dwm-caption-hit-fixture/check.mjs /tmp/execute-runtime /tmp/dwm-pe --ordinary
CHROME=/path/to/chromium node lib/wine/dwm-caption-hit-fixture/check.mjs /tmp/execute-runtime /tmp/dwm-pe --disabled
```

The AMD64 browser test compares live maximize/close results against actual
browser buttons for normal and mirrored chrome, and physically clicks the
tested close location. It also tests a hidden frame, app cloak/uncloak,
an outside point, a different valid window, a stale previously-positive
window, a fabricated handle, signed negative/client points, null output
and a deliberately CSS-moved frame. It does not independently prove
minimize, multi-monitor input, or real installed Windows applications.
