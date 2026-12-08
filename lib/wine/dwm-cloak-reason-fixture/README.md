# Opt-in DWM owned-window cloak reason

[Microsoft's DWMWINDOWATTRIBUTE contract](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ne-dwmapi-dwmwindowattribute)
distinguishes an application's direct cloak (1) from a cloak inherited from
a window's owner (4). Execute already hides a true owned popup with its
owner, but its ordinary query historically reports the app reason (1) even
for a pure owner cloak. The separately built diagnostic DWM PE asks the
same guest server for a different reason only on a valid same-process
owned top-level HWND whose first actual app cloak is on an ancestor
owner. Direct application cloak remains 1, and the ordinary query path
keeps legacy values. This does not define native mixed direct/inherited
or WS_CHILD combinations, shell cloaking or native notification behavior.

The fixture uses actual root, popup, nested owned popup and independent
HWNDs and physically advances seven scenes through the independent
window. It verifies retained backing pixels and guest WS_VISIBLE state,
CSS presentation and real browser hit-testing, direct/inherited reason,
opposite owner reassignment, and stale/invalid queries that leave output
untouched. Reassigning an owner uses the existing real private owner
broker; the test first verifies ordinary compact
`SetWindowLongPtrW(GWLP_HWNDPARENT)` remains unsupported and does not
alter ownership. No guest caller gains new public USER exports.

Build into a fresh temporary output using pinned Wine and a matched
ordinary Execute runtime. The helper builds the server and separate DWM PE
variants; it leaves the supplied runtime untouched and keeps the existing
renderer/Worker source for this exact base.

```sh
ZIG=/path/to/zig node build.mjs /tmp/dwm-owner /path/to/pinned/wine /path/to/execute-runtime
CHROME=/path/to/chromium node check.mjs /tmp/dwm-owner
CHROME=/path/to/chromium node check.mjs /tmp/dwm-owner --ordinary
```

Both variants run identical AMD64 probe bytes with actual Chromium
interactions. Nothing selects the alternate DWM provider by default.
No dependency on the separate caption hit-test operation, Windows host
API, or real installed applications is implied.
