# Wine DXGI enumeration frontend

The default AMD64 build includes the factory and adapter interfaces. A guest
factory snapshots the browser WebGPU adapter, or enumerates zero adapters
when WebGPU is unavailable. The fixture creates a real WebGPU worker device and gives
the guest an explicitly scoped adapter snapshot before creating a factory.
Only the backend's generic software/unspecified classification and a locally
generated LUID are used. No raw GPU adapter identifier, PCI IDs, driver
version, physical monitor, or memory quantities are inferred or exposed.
On actual WebGPU fallback, DXGI reports `DXGI_ADAPTER_FLAG_SOFTWARE`.

The Wine entry points `CreateDXGIFactory`, `CreateDXGIFactory1` and
`CreateDXGIFactory2` share the browser snapshot. Factory interfaces extend
through `IDXGIFactory7` via the two newer creation functions, and adapter
interfaces through `IDXGIAdapter4`:
enumeration, descriptors, canonical IUnknown, factory parent and lifetime,
private raw data and retained COM data, generation-based `IsCurrent`, and
`EnumAdapterByLuid` over the factory snapshot. A WebGPU software adapter is
reported through normal enumeration. `EnumWarpAdapter` returns
`DXGI_ERROR_NOT_FOUND` because the browser inventory has no built-in WARP device.
When a guest explicitly loads Windows `d3d10warp.dll`, the runtime's
`CreateSoftwareAdapter` calls its `OpenAdapter10_2`, queries supported
versions, and retains the driver until the last adapter release. This
explicit adapter has a separate guest-local LUID. It does not expose
the browser's DXCore facet or a D3D11 device. The guest driver receives
`E_NOTIMPL` for kernel-private data queries.
Changing the active adapter invalidates old factory snapshots and signals
registered guest events without releasing their adapters. Registrations own
a duplicate handle until unregistered or the factory is released. GPU
preference uses the same single-adapter snapshot and tearing is reported as
unavailable. The test configuration hook can change the inventory at runtime.
The production browser initializes the inventory once per process and does
not feed host hot-plug changes into it.

## Source and dependencies

Build-time includes preserve the pinned Wine 11.23 source and notices:
selected Factory/Adapter methods and creation wrappers come from
`dlls/dxgi/{factory,adapter,dxgi_main}.c`; private data behavior is taken from
`dlls/dxgi/utils.c` and `include/wine/wined3d.h`, using Wine's
`include/wine/list.h`. The adapter snapshot and allocation/lifetime wiring
are the browser port. This code is LGPL-2.1-or-later; see the pinned
`vendor/wine/COPYING.LIB` and each upstream source notice. No third-party
GPU runtime or compiler was added.

The stock Wine `d3d11` is coupled to `dxgi` and `wined3d` (see each
`Makefile.in`). The stock DXGI factory calls `wined3d_create(0)`; even the
Wine no-3D adapter's initialization depends on D3DKMT and monitor discovery.
It also has no meaningful draw/compute implementation. The browser still
needs an actual wined3d-compatible GPU device and resource/context/lifetime
implementation under these COM objects. Do not use this adapter snapshot
to claim a supported D3D feature level or make the public D3D11 texture test
pass artificially.

Run with a matching Execute build, Zig and Chromium:

```sh
ZIG=/path/to/zig CHROME=/path/to/chromium \
  node lib/tests/fixtures/dxgi-factory/check.mjs path/to/runtime-build
```

Set `EXECUTE_WEBGPU_SOFTWARE=1` to verify the actual Chromium SwiftShader
software classification. `EXECUTE_WINE_SOURCE` may select the same locally
initialized Wine submodule used for the runtime. The fixture builds and
loads the separate AMD64 DXGI PE and verifies COM behavior in Execute,
rather than treating JavaScript object identity or export names as proof.

## Browser-backed Device and Surface

The separate `browserSurface` build option adds an explicit private attach
function for the registered browser adapter. It returns public
`IDXGIDevice` / `IDXGISurface` interfaces for a bounded, one-sample BGRA8
dynamic CPU-write surface. The surface keeps its real device alive, its device
keeps the real adapter alive, and public `GetDevice` / `GetAdapter` return
those same owning COM objects. The mapped staging allocation is padded;
`Unmap` uploads only the bounded, read-validated span through the opted-in
worker. Unsupported map modes, output, render/shader bindings, memory
residency, threading priority, share handles and swapchains give explicit
errors. This opt-in build does not add `d3d11.dll`.

The private presentation hook passes the same texture identity and its
producer/completion serial to the browser renderer. A consumer can lease that
identity past guest COM release; final lease release retires the resource.
The lease guarantees lifetime and ordering, not immutable pixels if a live
guest writes to the texture again. A DComp implementation must separately
publish a stable snapshot at EndDraw/Commit. The fixture presents directly to
the renderer canvas; it does not claim that DComp consumes these textures yet.

```sh
ZIG=/path/to/zig CHROME=/path/to/chromium \
  node lib/tests/fixtures/dxgi-browser-surface/check.mjs path/to/matching-runtime-build
```

The test builds a distinct opt-in DXGI DLL and AMD64 guest, verifies that the
same DLL cannot attach a renderer under an ordinary guest launch, then checks
the real browser canvas with the public DXGI objects, including the retained
worker texture after their release. The supplied runtime must match the
current private gate table. Set `EXECUTE_WEBGPU_SOFTWARE=1` for SwiftShader.

## D3D11 composition swap chains

The browser D3D11 runtime implements partial `Present1` on flip-sequential
composition chains. The [DXGI presentation parameters](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_2/ns-dxgi1_2-dxgi_present_parameters)
describe the new pixels and the scroll destination. Before publication,
GPU copies fill gaps in the dirty rectangles from the last presented
buffer, subtracting the scroll offset inside the destination. Dirty pixels
take precedence. Full frames and the first present after a resize have
no gaps to restore. [Flip-discard](https://learn.microsoft.com/en-us/windows/win32/api/dxgi/ne-dxgi-dxgi_swap_effect)
does not accept partial presentation.

The `d3d10-interop` guest checks overlapping rectangles, scroll direction,
test-only presents and two- and three-buffer rotation by reading back the
presented texture. Run the desktop suite with `EXECUTE_TEST_WEBGPU=1`.

## Isolated composition snapshot handoff

`--composition` on the surface fixture opens a real guest HWND and paints its
qualified browser texture snapshot into that window's composition canvas.
The WebGPU worker submits `copyTextureToTexture` into a scratch
`OffscreenCanvas`, then transfers an immutable `ImageBitmap`. There is no
CPU readback in this path: the guarded test fails on `mapAsync`,
`copyTextureToBuffer`, or a worker canvas pixel read. The browser-side pixel
assertions are separate. This verifies graphics API ordering and native
browser results under Chromium, not hardware zero-copy.

The compositor applies only a current device token, monotonic generation
and committed producer serial, retains its last good image across device
destruction and ignores or closes late, stale, duplicate and aborted
snapshots. This handoff is opt-in. It is not wired into the standard
`DCompositionCreateDevice3` non-NULL path or arbitrary D3D11 devices; that
still requires the real shared device and composition-surface ABI.

```sh
node lib/tests/graphics-composition-snapshot.mjs
node lib/tests/fixtures/dxgi-browser-surface/check.mjs path/to/matching-runtime-build --composition
```

## D3D11 Texture2D descriptor and transfer leaf

The separate `typedTexture2D` build option (requires `browserSurface`)
takes SDK `D3D11_TEXTURE2D_DESC` / `D3D11_SUBRESOURCE_DATA`. It retains
Wine's mip normalization and relevant resource-shape predicates from
the pinned `d3d11/{texture,utils}.c` and `wine/wined3d.h`. The opt-in
browser leaf validates only the subset it can allocate: a BGRA8 UNORM,
single-sample, single-mip, single-array DEFAULT texture with no CPU,
misc, shader or render-target bindings. Malformed descriptors return
`E_INVALIDARG`, valid but unavailable layouts return an unsupported
error, and validation with no output returns `S_FALSE` without submitting
any work. Initial data and updates use direct bounded pitched copies
through the renderer Worker. This produces a real DXGI texture projection,
not a public `ID3D11Texture2D` with a missing owning device. This source
uses the pinned Wine LGPL component license and notices listed above.

```sh
node lib/tests/fixtures/dcomp-browser-texture/check.mjs path/to/matching-runtime-build --typed-texture
```

The real AMD64 test runs the descriptor/negative checks and feeds the
same pitched subresource data path to public opt-in DComp `BeginDraw`;
EndDraw/Commit still controls visible pixels. Behavioral scope is separate
from standard device creation: no `d3d11.dll`, fake feature level, host
WARP, default loader change, or shader compiler in this leaf.

### Graphics implementation strategy

Reuse Wine for COM identity, API validation, resource lifetime and device
negotiation. Keep browser adapter queries, GPU submission and presentation
in the browser backend. Measure guest CPU time, texture transfers and frame
latency before moving more work into WebAssembly or WebGPU.

The Windows Calculator dev host loads the installed Direct3D, DXGI and
DirectComposition libraries with the guest WARP driver. That path exercises
the guest kernel interfaces independently of these WebGPU fixtures.
See the [DXBC checks](../../tests/fixtures/dxbc-webgpu/README.md)
for the browser translator and WebGPU pixel tests.

### Private SDK D3D11 aggregate

The separate explicit `d3d11ComFixture` build enables
`ExecuteDxgiCreateD3D11FixtureDevice` which creates and registers one test DXGI owner before publication. No
existing DXGI object gains a new interface after construction.
That shares controlling IUnknown between the D3D11 device and its DXGI
device, and between a D3D11 texture, D3D11 resource/device child, and DXGI
surface. The immediate context has a distinct IUnknown and retains its
parent only when externally referenced. The Wine 11.23
`dlls/d3d11/device.c` outer IUnknown forwarders and immediate-context
reference transition and `dlls/d3d11/texture.c` resource type method are
extracted with their notices. Checked SDK signatures give the exact
base-vtable layout, not pointers to dynamically guessed slots.

That private object implements a narrow one-subresource BGRA8 texture
profile, full-surface `UpdateSubresource`, and true device/resource/context
ownership. The dedicated DComp fixture can obtain the actual
`ID3D11Texture2D` in BeginDraw and submit through its immediate context;
it is the existing attested renderer resource and is snapped only when
EndDraw freezes it. The standalone test device returns
10_0 from GetFeatureLevel. Unimplemented HRESULT methods return E_NOTIMPL.
A call to the fixture's unsupported no-result methods terminates the
opt-in guest with a diagnostic exit code.
Invalid pitch and non-D3D11 resources likewise never get to the Worker.

There is still no public `D3D11CreateDevice`, default exposure, D3D11
feature level, shader input binding, broad texture support, or WinUI claim.
Enabling a real public device requires the independently verified format,
resource, draw/state, shader, and device-loss contract for its chosen
feature profile. The GPU shader Worker experiment is intentionally
independent of this COM fixture.

### Explicit render-target clear fixture

The further opt-in `d3d11RtvFixture` build admits one actual
`D3D11_BIND_RENDER_TARGET` BGRA8 texture subresource (2D, sample count one,
no array, no depth or UAV, mip zero), and a true
`ID3D11RenderTargetView` that owns a texture reference. It implements
Wine-derived view/resource/desc semantics and validates the target,
view description, and parent device before a clear. This fixture's
supported clear values are finite normalized RGBA floats; out-of-profile
calls fail closed rather than silently accepting unsupported behavior.

The existing opt-in test operation `0xffff0101` v2 adds command 9
(allocate BGRA8 render target; existing width/height bounds) and command
10 (clear issued target; exactly four little-endian float32 components, no
dimensions or pitch). The associated broker records only issued live
target tokens and checks ownership before the process reads those 16
guest bytes. The copied bytes, never a guest pointer or shared guest
memory, go to the test provider. After independent target validation,
the graphics transport checks device token and texture generation and
submits a WebGPU render pass with `loadOp: "clear"` on the same
`GPUDevice`. Successful clears use the existing producer serial and
snapshot/fence machinery. The regular renderer is not opted in, and
default guest launch still cannot access this operation.

The AMD64 Chromium regression renders through the view after releasing
its original texture interface. It checks a color remains frozen after
another clear and after GPU device loss; rejects wrong format, mip,
shape, NaN color, stale or foreign resource generations; and checks
releases of resource and view ownership. Color assertion reads are
outside the renderer, which prohibits CPU readback. This is not a
public D3D11 device, feature level, or Windows/WinUI compatibility claim.

### Device removal and public creation boundary

The private COM fixture polls the actual browser device through
`ID3D11Device::GetDeviceRemovedReason`. Fixture v2 command 11 is a scalar,
zero-payload query, disabled outside the associated test process. The
provider subscribes to the original renderer device's loss promise, so
creating a newer device in the same Worker cannot revive an older
aggregate. It returns `S_OK` live or `DXGI_ERROR_DEVICE_REMOVED` on
reported loss, not guessed driver-specific HUNG/RESET causes. This
follows the [SDK removal contract] rather than pinned Wine's current
always-success stub.

A future public `D3D11CreateDevice` must select a verified renderer profile
before publishing COM outputs. Preserve Wine's controlling IUnknown,
private data and HRESULTs across D3D11 and DXGI. DComp BeginDraw should
return that device's texture and update origin, with snapshots published
at Commit. WinUI also queries Device4 removal events and D2D/DWrite.
Pinned Wine 11.23's factory negotiates
adapter, driver type, feature-level order, initializes the DXGI aggregate,
then queries the actual level and immediate context. Its WARP path falls
back to another backend; that must not be exposed as browser WARP.
Even the minimum [feature level 9_1] needs runtime conformance coverage
across typed usage and format combinations, shader and input layouts,
buffer and resource bindings, fixed depth/blend/raster state and samplers.
The private RTV fixture supports allocation, clear and same-format GPU copy of
single-mip, single-sample BGRA8 and RGBA8 render targets within the device
limits. The D3D11 runtime requests up to 16384 pixels per edge and 2048
array layers, subject to the adapter's advertised limits.
CPU uploads and readback use the 128-by-128 path. The fixture's presentation
and draw pipeline still uses BGRA8.

[SDK removal contract]: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11device-getdeviceremovedreason
[feature level 9_1]: https://learn.microsoft.com/en-us/windows/win32/direct3d11/overviews-direct3d-11-devices-downlevel-intro

### Private immutable vertex buffer

The explicit `d3d11VertexFixture` build supports a narrow
`ID3D11Device::CreateBuffer` descriptor: `IMMUTABLE`, exactly
`VERTEX_BUFFER`, no CPU/misc/structured flags, nonzero four-byte-aligned
size at most 64 KiB, and supplied initialization data. A null output
validates without uploading, per the [CreateBuffer contract]. Image pitch
fields do not affect the buffer's byte span. The real SDK
`ID3D11Buffer`/DeviceChild/Resource identities hold their owning device
until final release, using shape methods extracted from the pinned
Wine source with notices.

Existing private v2 command 12 takes only that exact byte span. The
process validates the guest range and forwards a bounded owned copy, not
a guest pointer. The existing WebGPU renderer creates a vertex-only GPU
buffer mapped at creation; it supplies no later write API. The typed
worker checks ownership, generation, budget and loss. Command 4 releases
the issued resource as before.

The browser fixture renders a deliberately asymmetric triangle with a
fixed **test-side** shader directly from that GPUBuffer after the guest
rewrites its CPU array. It checks original raster pixels, no renderer
readback, and rejects wrong type, spoofed type, stale generation, foreign
device, and removed device. This neither adds a real guest shader/Draw
entry point nor expands the ordinary device's feature profile.

[CreateBuffer contract]: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11device-createbuffer

### Private SDK shader and input-layout objects

The separate `d3d11ShaderFixture` build exposes the real seven-slot SDK
DeviceChild ABI for vertex shaders, pixel shaders, and input layouts on
its explicit device only. It accepts one full-DXBC vertex input profile,
`POSITION0` float4 at slot/offset zero and no instances, and the standalone
resource-free shader subset verified by the DXBC stage fixture.
Class linkage and unsupported input profiles are not implemented.

The existing v2 fixture bridge adds command 13 (shader stage selector,
validate/publish bit and bounded DXBC range) and command 14 (same
validate/publish bit, full DXBC and one AMD64 SDK input element). The
latter uses a fixed pair of guest addresses to the DXBC and descriptor.
The opt-in process checks the pair, SDK descriptor, bounded semantic name
and DXBC memory ranges before forwarding plain data. There is no guest
pointer in a transferred object. Command 4 retires the owning module or
layout on final COM release.

Passing a null output still validates all supplied inputs. It does not
register any persistent slots: shaders may instantiate a transient
WebGPU module to check compilation diagnostics, and layouts check the
original parsed signature. A valid null-output request returns
`S_FALSE`. Persistent objects hold their DeviceChild identity and the
original device until last release. Two distinct native SDK-created VS
objects reuse one native-created layout on the same GPUDevice; the
proof validates real WebGPU pipelines, not a D3D Draw call. It requires
an explicit local digest-pinned compiler artifact, which is not shipped.

### Private immediate-context binding and lifetime

The further `d3d11BindingFixture` build implements SDK
`IASet/GetInputLayout`, `VSSet/GetShader`, `PSSet/GetShader`, and
`ClearState` for the only three tracked context bindings. It follows the
[SDK shader binding contract]: a null bind unbinds and readback returns
an owned COM reference. Class instances are out of this fixture's
profile. Wrong type, unknown object, another owner, or observed device
loss leaves the previous bindings unchanged.

Internal shader pins are separate from external COM references. The
last external shader reference can disappear while the bound module
remains alive, and a getter can acquire it again. The immediate-context
state also survives release/reacquisition of the context while the
device remains alive. On final device release its bound children are
retired before the owning GPU fixture closes, rather than retaining a
device cycle. This scoped context holds no unimplemented pipeline state.

A private validation-only export snapshots the exact native binding
tuple and uses v2 command 15 to send three bounded opaque resource IDs
(VS, PS and layout). The associated renderer checks their types,
generation and owner and validates a real compatible WebGPU pipeline.
It does not publish a pipeline, submit a Draw, or change rendering
capabilities. No public D3D11 device, feature level or compiler
distribution is enabled.

[SDK shader binding contract]: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-vssetshader

A separate opt-in `d3d11IoFixture` tests the narrow slot-zero vertex-input and
single-BGRA8-target bindings using a real initialized renderer. Only external
buffer/surface COM references retain the device; bound buffers and bound views
hold internal pins. Each view pins its resource until retired, and restores its
external surface reference when returned to a caller after its last external
reference dropped. This leaves no device/context/resource ownership cycle.
The opt-in does not implement Draw, output depth or public D3D11 creation.

The optional `d3d11DrawFixture` combines the private I/O and shader binding
fixtures. It accepts only a bounded SDK non-indexed triangle-list Draw with the fixture's complete
triangle-list, shader and single-target state. Operation 16 of the existing
opt-in graphics bridge carries four typed tokens, an aligned buffer offset, a start vertex, and a count
after target admission; no guest address is forwarded. Offset, start and count
must fit without overflow in the immutable stride-16 buffer. The fixture rechecks
shader and resource ownership/generation after async pipeline compilation
and stores the real rendering submission as the target's DComp producer.
It does not enable public D3D11, change the default renderer, or ship
shader compiler binaries.

### Private D3D11 full-resource copy

The opt-in RTV aggregate implements the SDK
`ID3D11DeviceContext::CopyResource` method for two distinct same-device
DEFAULT render targets of identical size in its single-subresource BGRA8
UNORM profile. This is not general D3D11 copy support. The source must have
a submitted producer. Null, self, foreign, busy, unused, mismatched or
lost resources leave the destination and its last published producer
unchanged. The context takes live references to both objects while it
submits, without invoking methods on any foreign object. The guest waits
for submission, not for GPU completion.

The existing diagnostic operation's **v2** command 17 passes only two
broker-issued render-target IDs (destination in the resource field, source
in the width field; all remaining fields zero). The private **v3** command
17 remains D3D9 viewport. The broker and owning renderer separately validate
resource admission. The queued Worker uses WebGPU `copyTextureToTexture`;
it submits no CPU pixel reads and only publishes a successful destination
producer. DComp's existing EndDraw/Commit path retains that copied frame
after the source is released. Public/default device creation is unchanged.

```sh
EXECUTE_WEBGPU_SOFTWARE=1 ZIG=/path/to/zig CHROME=/path/to/chromium \
  node lib/tests/fixtures/dcomp-browser-texture/check.mjs path/to/matching-runtime-build --copy-fixture
```

### Private D3D11 subresource copy

The RTV fixture also supports the SDK `CopySubresourceRegion` subset
for mip/array zero, same-owner textures of the same BGRA8 format. It
allows different source/destination extents, a positive in-bounds box
or a null box for the whole source, and a bounded destination offset.
It rejects nonzero depth/subresources, overlapping self-copies, foreign,
invalid, busy or lost resources, and partial writes into destinations
without a prior producer. This leaves the destination's untouched pixels
and producer intact on rejection. The guest SDK method is void; only
the diagnostic broker has an explicit error status.

V2 command 18 uses the command 17 render-target IDs plus six little-endian
DWORDs: source X/Y, width/height, destination X/Y. The associated process
broker verifies both IDs before the guest span is read. The worker
revalidates shape and submits to the same WebGPU texture-copy method as
command 17; no CPU readback is used.

```sh
EXECUTE_WEBGPU_SOFTWARE=1 ZIG=/path/to/zig CHROME=/path/to/chromium \
  node lib/tests/fixtures/dcomp-browser-texture/check.mjs path/to/matching-runtime-build --copy-region-fixture
```

### Private CPU-read staging Map

The independently enabled `d3d11ReadbackFixture` does not change the
public/default loader. It stages a same-size BGRA8 RTV copy into
a single-subresource `D3D11_USAGE_STAGING` CPU-read texture. Only immediate
context `Map(D3D11_MAP_READ, 0)` is implemented; DO_NOT_WAIT, shader/render
bindings on staging, write access and region copy to staging are not.
The SDK call blocks its guest worker, never the browser UI. A mapped
resource rejects GPU writes until Unmap; its guest-local bytes live until
Unmap or final Release. Removed devices cannot publish a new mapping.
Previously returned CPU bytes are local snapshots, not live GPU mappings.

Private v2 command 19 allocates the dedicated staging resource, command
17 retains the full GPU-only copy, command 20 runs explicit readback only.
The browser submits `copyTextureToBuffer` and asynchronously maps the
temporary GPU buffer, removing WebGPU row padding. Only the associated
broker may copy the bounded tight BGRA reply into a fresh shared buffer for
the calling guest worker; guest addresses never leave that worker. It
validates writable guest pages before and after waiting. Ordinary drawing,
presentation and composition do not invoke this readback.

```sh
EXECUTE_WEBGPU_SOFTWARE=1 ZIG=/path/to/zig CHROME=/path/to/chromium \
  node lib/tests/fixtures/dcomp-browser-texture/check.mjs path/to/matching-runtime-build --readback-fixture
```

### Private one-window DXGI swapchain

The separately enabled HWND fixture exposes a bounded
`IDXGIFactory1::CreateSwapChain` / `IDXGISwapChain` for a real same-thread
guest HWND. It accepts one windowed BGRA8 sequential (non-flip)
render-target buffer, and `Present(0,0)`. Factory/device identity,
GetBuffer(0), GetDesc, GetLastPresentCount and COM reference lifetimes are
real. No other IDXGISwapChain version, resizing, fullscreen, Present flags
or vblank behavior is advertised.

In private v2, command 21 associates/revokes a live HWND with its issued
render-target token. Only the bound PID/TID and exact live window can
present that token with command 5. The browser uses a frozen bitmap of
the owning GPU submission, without CPU pixel readback, and checks the
same live HWND again before painting. The bitmap is closed on publication
or rejection. Hidden windows do not present; lost or retired windows do
not publish another frame. Chain Release revokes the binding separately
from GPU backbuffer lifetime; borrowed buffer interfaces remain owned
until their final release.

```sh
EXECUTE_WEBGPU_SOFTWARE=1 ZIG=/path/to/zig CHROME=/path/to/chromium \
  node lib/tests/fixtures/dcomp-browser-texture/check.mjs path/to/matching-runtime-build --swapchain-fixture
```

The optional combined `--swapchain-readback-fixture` builds both fixtures
and checks the independent launch flags alone and together. The combined
AMD64 guest reads its actual HWND-owned backbuffer through a separate
staging texture before Present, and once after the swapchain releases its
own backbuffer reference. The routine HWND Present remains GPU-only.

### Private opaque browser-backed DComp surfaces

The attested same-device BGRA8 browser DComp surface accepts
`DXGI_ALPHA_MODE_IGNORE` and `DXGI_ALPHA_MODE_UNSPECIFIED` (which
[DirectComposition defines as an alias for IGNORE]), alongside the
existing premultiplied mode. Straight alpha is not supported. The surface
is still transparent until initialized and committed; only the submitted
snapshot becomes opaque. The raw GPU texture, including stored alpha,
is unchanged. The ordinary DXGI HWND Present and default bundled DComp
are unchanged.

Opt-in v2 freeze (command 7) uses its formerly-zero first scalar field:
zero is the existing premultiplied path, one requests opaque output.
No guest payload or pointer is read. This requires the existing
associated composition-snapshot provider and a WebGPU renderer with
opaque snapshot support. EndDraw freezes an ordered GPU copy into the
scratch canvas, whose WebGPU opaque mode ignores alpha when exporting the
immutable bitmap. No CPU readback is used in the composition path.
Rendering the frozen pixels still requires a successful Commit.

The native AMD64 test switches between premultiplied, ignored and
unspecified-alpha surfaces on one real HWND and WebGPU device, including
uninitialized/unsupported independent cases, resource retirement and
device loss. A separate WebGPU test uses explicit test-only readback to
verify the original GPU texture does not change. This does not implement
public WARP/D3D11 creation or assert WinUI compatibility.

[DirectComposition defines as an alias for IGNORE]: https://learn.microsoft.com/en-us/windows/win32/api/dcomp/nf-dcomp-idcompositiondevice2-createsurface

```sh
EXECUTE_WEBGPU_SOFTWARE=1 ZIG=/path/to/zig CHROME=/path/to/chromium \
  node lib/tests/fixtures/dcomp-browser-texture/check.mjs path/to/matching-runtime-build --opaque-alpha
```
