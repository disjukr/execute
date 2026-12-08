# Guest software DXGI texture proof

Run with a built Execute runtime and Zig:

```sh
node lib/tests/fixtures/dxgi-software/check.mjs path/to/runtime-build
```

The script builds a freestanding AMD64 guest PE and runs it through Execute's
Wasm runtime. The fixture creates a CPU-backed, single-sample BGRA8 surface,
checks DXGI COM identity and ownership, and verifies uploads with padded pitch,
rectangle updates, mapping, and a copy that survives subsequent updates.
It also checks an owned, typed BGRA8 render-target view that clears only the
view pixels with saturated and rounded color values, without touching row
padding. Conversion follows [D3D11.3 §3.2.3.6](https://microsoft.github.io/DirectX-Specs/d3d/archive/D3D11_3_FunctionalSpec.htm).
Foreign device, staging view, incompatible format, and mapped resource operations
must fail.
Rejected dimensions, bindings and interface requests are not treated as
success. This single-threaded test provider is not bundled or registered.

## Browser composition proof

With a runtime built from the matching checkout using `--with-tests` and
Chromium on the path (or set `CHROME`), run:

```sh
node lib/tests/fixtures/dxgi-software/check-browser.mjs path/to/runtime-build
```

This builds a separate test-only DComp DLL. Its software provider is not
bundled or registered in ordinary builds; the production factory still
rejects non-NULL renderers. It is not a WARP or D3D11 device and does not expose
a feature level, shader pipeline, swapchain or Direct2D drawing context.

The guest PE gets an actual same-device DXGI texture from BeginDraw and
fills its bytes through the private immediate context, then copies to a
read-only staging texture and checks the padded CPU readback. To change the
dirty rectangle it clears a separate typed render texture and copies those
pixels into the update texture before EndDraw. The private
resource device takes the SDK texture descriptor and copies initial pitched
bytes before publishing any result. The texture and its DXGI projection share
one controlling IUnknown; GetDevice through either returns the actual owning
device, not a wrapper around another device.
The context has its own reference-counted identity and keeps the same
device alive. Its synchronous upload/copy/readback implement a single
BGRA8 mip and array layer, reject cross-device or self-copy, mapped resources,
invalid pitches and out-of-bounds boxes, and only permit context readback
from CPU-read staging textures. Chromium asserts real
canvas pixels: no update until EndDraw **and** Commit, correct blending of
premultiplied BGRA, a dirty rectangle that moves atomically with its visual
while preserving surrounding pixels, and detached content disappearing only
at commit. It checks that a late write to a retained update texture cannot
alter the frozen snapshot and that COM identity and references survive
release of the caller's renderer and surface references.

To keep this fixture independent of a future graphics backend, it copies a
complete fixed-size image in the existing composition transaction. The
fixture DComp surfaces are bounded to 128×128. A general backend should
add retained texture identities and copy only dirty tiles rather than
retransmitting the full image on every visual commit.


## Boundary for a public D3D11 implementation

The fixture deliberately exposes only its private resource/device IIDs. It
does not provide a public ID3D11Texture2D with a broken GetDevice. The public
texture derives from ID3D11DeviceChild, whose GetDevice must supply the actual
ID3D11Device. In turn, a public device must return both a usable immediate
context and a coherent feature level. Returning a DXGI-only object as that
device, or a feature-level enum with no corresponding renderer, would let a
guest proceed into invalid calls rather than simplify compatibility.

A first public backend should:

1. Keep one device identity across D3D11 and DXGI, and one resource identity
   across ID3D11Texture2D / ID3D11Resource / IDXGISurface. Implement actual
   context, device and resource lifetimes, descriptor validation and supported
   format/binding queries before registering a factory. Gate it behind explicit
   opt-in and do not claim WARP or a feature level that it cannot satisfy.
2. Support real pitched initialization/upload, whole-view clear, a copy to a
   staging resource and readback, and then verify nontrivial color/geometry on
   DComp's same-device update texture. Unsupported formats, views, resource
   types and cross-device operations must not produce successful objects.
3. Add a genuine rendering backend (including required shader/draw operations)
   and select an advertised feature level only after its limits and required
   operations are tested. The first Notepad graphics path requests WARP with
   BGRA support and default feature levels, obtains the device's IUnknown and
   passes that into DCompositionCreateDevice3. The packaged app and WinUI are
   the final differential, not this private-resource fixture.

This shape keeps the software storage and transaction proof reusable without
locking the public device to a CPU-only adapter or forwarding guest rendering
to native Windows.
