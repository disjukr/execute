# Ordinary D3D9 X8 behavior reference

This standalone SDK program imports the platform's `d3d9.dll`. It does not
use Execute's private raster-state command, authored D3D9 DLL, test flags,
renderer, or browser. It is not a runtime package input.

From the repository root, using the pinned Zig 0.16.0:

```sh
zig cc -target x86_64-windows-gnu -std=c17 -Wall -Wextra -Werror \
  lib/tests/fixtures/d3d9-native-reference/probe.c -ld3d9 -luser32 \
  -o /path/outside/repo/d3d9-x8-native-reference.exe
```

Run the exact same EXE on (1) an interactive Windows x64 desktop with a HAL
adapter, then (2) a separate environment with the repository's pinned
Wine (commit `6a4bd25bb98dd0a840bef4a5ee8e8f4e07f3a987`). Record the EXE SHA256,
OS/Wine version, driver/adapter identity, stdout/stderr and exit code. Use a
separate temporary execution directory and no app-local DLL overrides; do not
guess whether a remote/headless session uses the same adapter. The app creates,
resizes and destroys one hidden test HWND with WS_EX_NOACTIVATE and
D3DCREATE_NOWINDOWCHANGES. Launch with redirected output and no console
window. It reports adapter context and samples foreground at cleanup:
whether the test HWND is foreground then and whether foreground identity
matches the initial sample. It does not log other window identities or
change display modes, files, host configuration, or settings.

Expected verification stages:

- Default adapter: query its display mode and windowed X8/UNKNOWN checks and
  X8 render-target surface use. Factory/device must agree on the color-write
  capability; a missing X8/HAL or color-write feature reports skip (exit 77),
  not a pass. The test creates with explicit X8 and zero size/count, using the
  HWND's client size, and checks the actual backbuffer separately from the
  in/out presentation parameters. No A8, MSAA, MRT, depth, or exclusive mode.
- Actual backbuffer RGB, sampled before Present using ordinary
  `GetRenderTargetData`. Red/blue mask leaves the original green
  (`be145a` over `0a141e`). ALPHA-only leaves the X8 RGB background intact
  (`112233`); the high X bits are recorded, not interpreted as alpha.
  A zero mask must not block Clear (`667788`).
- Resize, then Reset while a normal backbuffer reference is held; report its
  HRESULT, cooperative state and returned presentation parameters. After a
  failure call only TestCooperativeLevel, resource Release and Reset. Release
  the backbuffer, repeat Reset with the same input, check the actual 96×72
  X8 backbuffer, default mask/viewport/scissor, and full RGB (`be8c5a`).
  Report returned presentation parameters without assuming Microsoft prose and
  Wine have the same writeback behavior.
- Exit 0 means all supported assertions passed; 1 is a mismatch or ordinary
  API failure. Scope is native format/lifecycle and pixels on this HAL only.
  No context-loss injection, Wine port coverage, browser results or Notepad
  implications.

References: [Microsoft D3D9 device creation](https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3d9-createdevice),
[render-state semantics](https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3drenderstatetype),
[Reset](https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9-reset),
[pinned Wine D3D9 tests](https://github.com/wine-mirror/wine/tree/6a4bd25bb98dd0a840bef4a5ee8e8f4e07f3a987/dlls/d3d9/tests).
