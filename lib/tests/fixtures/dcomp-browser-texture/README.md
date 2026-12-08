# Opt-in DComp browser renderer

The fixture builds separate AMD64 DXGI and DirectComposition DLLs and
loads them only into the fixture guest. Its DComp device attests the
actual issued browser `IDXGIDevice` and compares its controlling IUnknown
with the supplied renderer. A COM impostor which projects the real DXGI
interface while retaining a different IUnknown is rejected. The opt-in
`BeginDraw` returns a real, single-sample dynamic browser `IDXGISurface`
from the same DXGI device. Other rendering devices, foreign scenes,
`ID3D11Texture2D`, unsupported alpha/format/partial-atlas semantics and
dirty rectangles are not represented as successful operations.

`EndDraw` captures an immutable GPU-copy/transferable-bitmap snapshot on
the renderer Worker. It does not paint. `Commit` resolves opt-in browser
snapshot tokens in the existing HWND scene transaction and then paints
them under its transform/clip/opacity logic. The guest owning a token and
the last committed scene retaining it are separate lifetimes: replacing
or releasing the guest surface does not prematurely close a visible
bitmap. Renderer loss prevents a stale snapshot from entering a new
transaction without removing the last good pixels; replacing the scene
or closing it retires its retained bitmaps. Snapshot code does not read
pixels back to the CPU. Physical zero-copy is not asserted.

```sh
EXECUTE_WEBGPU_SOFTWARE=1 ZIG=/path/to/zig CHROME=/path/to/chromium \
  node lib/tests/fixtures/dcomp-browser-texture/check.mjs path/to/matching-runtime-build
```

The test checks actual HWND canvas pixels and exact browser bitmap closure
counts between controlled native guest operations. It exercises two
colors, captures while the old scene stays visible, mutates each retained
update after `EndDraw`, drops the caller surface reference, destroys the
real renderer device, refuses the stale Commit without blanking, then
clears and verifies final release. The default Execute build/loader still
does not opt into the browser renderer or a D3D11 device.
