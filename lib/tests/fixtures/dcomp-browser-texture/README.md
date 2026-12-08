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

Append `--com-fixture` to exercise the separate AMD64 SDK
`ID3D11Device` / `ID3D11DeviceContext` / `ID3D11Texture2D` base objects.
It verifies canonical IUnknown across views, child and immediate-context
parent ownership, private data held across interfaces, and real GPU
resource destruction at final release. The exact public-shaped fixture
path is DComp Device3 → BeginDraw(ID3D11Texture2D) → GetDevice →
GetImmediateContext → UpdateSubresource → EndDraw → Commit, with the same
before/after pixels and actual renderer-loss test. Separate negative
processes verify fail-stop exits for a nonexistent feature-level contract,
invalid pitch, and submitting a DXGI-only resource as a D3D11 resource
without writing a frame. The private attach, optional DComp branch, and
fixture command are not part of regular Execute launch.

The `--rtv-fixture` variant further enables the real BGRA8 render-target
profile. It verifies `CreateRenderTargetView` / `GetResource` /
`GetDevice` / `GetDesc` and distinct view identity. The view alone
suffices to keep the DComp texture alive after the original texture
interface is released. Clear pixels come from a WebGPU render
attachment on the same renderer and are frozen across later clears,
with no CPU readback in the renderer. The regression also covers
wrong profiles, stale/foreign GPU handles, disabled gates, invalid
guest color reads, NaN colors, and device loss.

The COM and RTV variants also check the native removal HRESULT: live is
`S_OK`; losing the actual renderer changes it to
`DXGI_ERROR_DEVICE_REMOVED`. Creating a fresh device in the same Worker
does not heal the previous COM object or disturb its last committed image.

Use `--vertex-fixture` to additionally validate the narrow immutable
SDK vertex-buffer profile. It transfers real AMD64 initial data to a
vertex-only WebGPU buffer. After the guest mirrors the source positions,
the fixture shader still draws the original left-hand triangle into a
same-device snapshot, without a renderer CPU readback. The Resource IID
keeps the GPU buffer alive after the original interface is released.
Final release, generation reuse, a foreign renderer device, and actual
device loss each prevent further use of the stale handle. No guest
shader pipeline or public D3D11 feature level is enabled.

Use `--shader-fixture /tmp/iridia-stages.wasm` after building the local
`iridia-webgpu --stages` compiler to verify native SDK VS/PS/layout
DeviceChildren. Passing NULL output validates but leaves module counts
unchanged, including when modules already exist. Native identity, private
data, wrong/truncated bytecode, invalid guest ranges and semantic pointers,
unsupported class linkage, wrong layout, reuse across matching VS
signatures, final release, and actual GPU device loss are checked. This
mode validates real GPU module/pipeline creation, not a public Draw path.

Use `--binding-fixture /tmp/iridia-stages.wasm` to additionally verify
actual SDK IA/VS/PS bindings. It checks null unbind, repeated binding,
typed owner rejection, replacement and readback after dropping all
caller references, and `ClearState`. The browser validates compatible
pipelines using the tuple selected by the AMD64 guest, before and after
a different VS replaces the first one. Actual renderer loss does not
change the bound tuple and the last committed DComp image is preserved.
The last context release retires the bound resources before closing
the device. This is pipeline validation, not a Draw test.

### Native input-assembler / output-merger ownership

Run with `--io-fixture` instead of `--vertex-fixture`; no shader compiler is
needed. This build adds only slot-zero `IASetVertexBuffers` /
`IAGetVertexBuffers`, triangle-list / undefined primitive topology,
`OMSetRenderTargets` / `OMGetRenderTargets` for one BGRA8 RTV and no
depth/stencil, and `ClearState` for tracked state. The immutable vertex range
must have stride 16 and at least three vertices after a 4-byte aligned offset.
Binding admission uses this exact device's typed object lists; wrong kind,
forged objects, out-of-range offsets and unsupported slots/topologies leave
the previously bound state untouched. A lost renderer also refuses setters.

The AMD64 probe releases its last external buffer/view/texture/context
references, reacquires the context and the exact original children through the
SDK getters, and checks release on unbind/rebind, ClearState and final device
teardown. The existing fixed-shader browser vertex probe separately confirms
the original GPU buffer still contains its initial pixels while bound. The
existing clear/EndDraw/Commit path is a separate DComp pixel regression; no
triangle is submitted by native SDK Draw in this test.

### Actual SDK Draw through WebGPU

`--draw-fixture /path/to/stages-bounded.wasm` combines the two binding
fixtures. Its AMD64 PE invokes SDK `Draw(6,1)` with a previously initialized
BGRA8 attachment, full-target viewport, immutable slot-zero float4 positions with
a 16-byte binding offset,
triangle-list topology, and pinned Wine DXBC shaders compiled by the optional
Iridia Worker. The WebGPU pass loads the existing red attachment, replaces
only the two triangle interiors' covered pixels with [0,64,128,255], and stores the
attachment. DComp freezes that producer, stages a subsequent yellow clear
on the original resource, then presents the frozen pixels only on Commit.
A second same-device texture stays cyan. The browser also deterministically
recycles the destination generation after real pipeline creation, before
submission; the stale Draw cannot touch either live texture. Invalid or
ordinary guest wire requests never read unadmitted pointers; loss prevents a
new draw, leaving the prior Commit visible. The renderer Worker does not
perform CPU readback.

This is a private, non-indexed triangle-list path: each draw is a positive multiple of
three vertices within the immutable buffer. The byte binding offset and the
start vertex address separate skip vertices; overflow is refused before GPU
submission. There is no culling, custom
rasterizer, depth/stencil, blending, resource-bindings or public D3D11 feature
level. The separately built Iridia Wasm is not included or shipped. Headless
SwiftShader shows correctness of WebGPU submission, not physical-GPU speed.
