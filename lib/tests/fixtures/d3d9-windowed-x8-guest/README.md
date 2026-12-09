# Private X8 Clear / Present on an authored guest HWND

This opt-in proof uses one authored AMD64 guest window and the existing
private D3D9 SDK shim. It does not register a public DLL, change the default
renderer, touch native window state, or run an installed application.

Use the matching Execute runtime build (the ordinary 617a69d archive is
appropriate for this exact source chain), an approved installed Chrome with
WebGL2, and the pinned Wine and Zig sources:

```powershell
$env:CHROME = '<absolute installed chrome.exe>'
$env:ZIG = '<absolute Zig 0.16.0 executable>'
$env:EXECUTE_WINE_SOURCE = '<pinned Wine 6a4bd25 checkout>'
node lib/tests/fixtures/d3d9-windowed-x8-guest/check.mjs <matching-build>
```

The driver builds only the authored fixture and existing fixture support,
starts a loopback allowlisted server, uses a disposable Chrome profile and
requires live compositor pixels. It does not fall back or change policies if
WebGL2 isn't available. For compilation alone, run `node build.mjs` with a
new output directory. An optional second check argument is the separate
sealed authored PE directory; the driver explicitly checks both expected
PE digests before serving it, never runs a native executable, and does not
remove that supplied directory. This mode doesn't need Zig or Wine inputs.

The guest creates a normal popup HWND with an unchanged 11×7 client and asks
the old private shim for its supported explicit-size IMMEDIATE profile. The
browser verifies a real opaque X8 probe, obtains private target operations on
that exact renderer, and reserves one target using the actual process-group
canvas and matching authenticated HWND/PID/TID. The local allocation policy
does not make any promise about guest presentation timing or DEFAULT
scheduling. The fixture rejects changed geometry rather than treating it as
success; public resize, cadence and Reset are out of scope.

The two authored Clear colors are visible only after their distinct real
fenced Present calls: RGBA [100,189,232,255] then [210,77,92,255]. The first
clear leaves the initial front pixel untouched and the second clear leaves
the previous presented pixel untouched. The driver checks exact request
order, increasing/fenced serials, one measured renderer generation,
no WebGL readbacks, and default/unassociated guest negative controls. After the
second Present, the guest destroys its own HWND before releasing the original
device. The target becomes inaccessible as soon as the owned surface closes,
but its measured renderer stays live until owner-bound Release retires both.
The guest never renders to or presents on a closed window. Browser correctness is not hardware acceleration proof.
