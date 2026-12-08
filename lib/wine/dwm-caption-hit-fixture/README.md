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

## Cross-check with the owned-cloak reason fixture

The [private owner-reason fixture](../dwm-cloak-reason-fixture/README.md)
and caption handler can also be tested together, without changing the
ordinary exports or default selection. With a matched ordinary runtime,
run the following from the repository root; the output should not
already exist:

```sh
B=/tmp/dwm-fixture-matrix
W=/path/to/pinned/wine
node lib/wine/dwm-cloak-reason-fixture/build.mjs "$B" "$W" /path/to/ordinary-runtime
node lib/wine/dwm-caption-hit-fixture/build.mjs "$B/both" "$W" --matrix
node lib/wine/dwm-caption-hit-fixture/build.mjs "$B/caption-only" "$W" --matrix-caption-only
mkdir "$B/reason-only"
cp "$B/both/probe.exe" "$B/reason-only/probe.exe"
cp "$B/owner-reason.dll" "$B/reason-only/caption.dll"
cp "$B/ordinary.dll" "$B/runtime/assets/dwmapi.dll"
cmp "$B/both/probe.exe" "$B/caption-only/probe.exe"

H=lib/wine/dwm-caption-hit-fixture/check.mjs
C=lib/wine/dwm-cloak-reason-fixture/check.mjs
node "$H" "$B/runtime" "$B/both" --reason-4
node "$H" "$B/runtime" "$B/caption-only" --reason-1
node "$H" "$B/runtime" "$B/reason-only" --without-caption
node "$H" "$B/runtime" "$B/both" --disabled
node "$H" "$B/runtime" "$B/both" --ordinary
node "$C" "$B" --combined-pe "$B/both/caption.dll"
node "$C" "$B"
node "$C" "$B" --ordinary
```

The first two commands using the caption checker run identical authored
PE bytes. A real owned popup has a positive caption hit, loses it during
an inherited cloak, and regains it on uncloaking. The combined build
distinguishes pure inherited reason 4; the caption-only build retains
legacy reason 1. Reason-only selection, ordinary selection, and the
combined PE with host caption permission disabled all leave caption hits
unhandled. The separate cloak checker intentionally does not grant host
caption permission; with the combined PE selected, its independent seven
physical window lifecycle scenes still see the opt-in cloak reason.

The probes assert actual Chromium HWND presentation, owned-window state
and hit behavior, not total API or native Windows compatibility.
