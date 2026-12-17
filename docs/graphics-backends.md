# Execute graphics backend design

## Current browser support

For AMD64 desktop and packaged applications, Execute selects the bundled DXGI, D3D10, D3D11, Direct2D and DirectComposition DLLs when WebGPU device creation succeeds. The loader also resolves D3D12 on demand. Notepad uses the WinAppSDK compositor. Calculator uses the Windows.UI.Xaml interop compositor provided by the bundled WinRT runtime and DComp. WinAppSDK uses D3D11 textures directly. Windows.UI.Xaml uses a separate presentation device so its DXGI atlas updates can continue after presentation device loss. Both apps use bundled UXTheme and WinTypes. Setting d3d11Preview to false, or launching without a WebGPU device in automatic mode, preserves the system driver route. Execute composites its retained scene in WebGPU when available. Solid fills use a constant color. Nine-grid coverage travels as A8 source tiles with separate color and insets, and identical masks can reuse a GPU texture. The Canvas renderer remains available after device loss. The compositor upload counters cover queue.writeTexture calls only. They exclude external images, CPU rasterization and GPU copies.

Build with `node lib/build.js OUTPUT`. Set `LaunchSpec.d3d11Preview` to `true` when a test must fail if the WebGPU device is unavailable. See [the fixture instructions](../dev/fixtures/README.md) for the optional, separately staged Iridia compiler and the Windows SDK probes. This profile currently supports the following operations.

- Standalone DXGI and D3D11 share a WebGPU device with composition. Tests cover BGRA clear, copy, bounded staging Map, and an immutable surface snapshot at EndDraw. A bitmap backup supports Canvas recovery.
- D3D11 implements part of feature level 10_0. The renderer translates a subset of DXBC vertex and pixel shaders to WGSL. It supports triangle lists with a single vertex stream, 16-bit or 32-bit indices, one texture and sampler, a rectangular scissor and separate color and alpha blend factors. Dynamic streams are limited to 4 MiB each. The first indexed draw after an unmap snapshots the stream. Further draws reuse it until the next write. Some unsupported COM methods still terminate the guest.
- D3D11 sampled 2D textures support BC1, BC2 and BC3 UNORM. The guest and broker validate the compressed row pitch and block alignment. A small mip still occupies at least one full 4×4 block. WebGPU devices with `texture-compression-bc` sample the compressed texture directly. The fallback expands each upload with Wine's WebAssembly decoder. The same rules apply to partial updates and array layers.
- Windowed DISCARD swap chains expose buffer zero and resolve zero dimensions from the client area. Resize requires releasing all back-buffer views and bindings. Present intervals 1 through 4 use browser animation frames with a timeout for suspended tabs. The host copies each presented buffer, so this does not model a native flip queue.
- Direct2D supports a DXGI surface device context, solid rectangles, scaled premultiplied BGRA images and text. Wine DirectWrite and FreeType feed grayscale coverage to WebGPU. Runs up to 1024 pixels on each axis share a 1024 × 1024 R8 atlas. Larger runs use separate textures. The renderer checks the bytes before reusing a run and drops the atlas entries when the shelves wrap. The [bundled DirectWrite engine](#directwrite) handles font lookup and rasterization.

The Calculator route uses DirectWrite glyph analysis, shared device brushes and CPU-addressable A8 and BGRA atlases. The composition channel resolves those surfaces by handle and snapshots visible tiles for WebGPU. Composition reserves immutable textures before allocating temporary blur targets, so changing layer order can preserve uploads. DXGI snapshots retain a bitmap for Canvas presentation if the GPU is lost. System XAML still runs in the guest. The bundled compositor projects visuals, reads live manipulation transforms, and translates supported Direct2D effect graphs into the browser compositor’s input format. The WebGPU path supports up to three nested rounded masks on axis-aligned integer bounds. The visual surface path handles vector shadows and geometric masks. Arbitrary offscreen scene capture and the full WinRT composition API remain outside this coverage. This route does not require the optional DXBC compiler. Other AMD64 packages also use the bundled DirectWrite engine.

Packaged Notepad uses the same composition path for its XAML controls. The editor binds a Direct2D DC render target to a guest HDC. DirectWrite supplies the glyph coverage. The WebGPU glyph pass blends that coverage over the destination pixels in tiles of up to 128 × 128 pixels. Each tile returns through a staging texture before GDI copies the clipped result back to the DC. This keeps immediate GDI reads coherent at the cost of a synchronous readback. If the graphics bridge cannot complete a tile, the DC blends it locally.

## Targets

| Guest API | Primary backend | Baseline |
| --- | --- | --- |
| DirectDraw and Direct3D through 9 | WebGL2 | Begin with fixed function, then cover D3D8/9 programmable rasterization and presentation. CPU paths remain useful as a reference. |
| Direct3D 10 and 11 | WebGPU | Begin with resource management, vertex/pixel draws and presentation, then compute and additional features. |
| Direct3D 12 | WebGPU direction, separate milestone | A distinct guest command/queue frontend; do not try to implement it by adding methods to D3D11. |

Choose the backend by the guest API and available capabilities at device creation, not per draw. Missing WebGPU does not trigger a silent D3D10+ fallback to WebGL. Do not advertise a D3D feature level until its required behavior is implemented; a working triangle is not feature-level conformance. Geometry and tessellation need separate lowering or emulation and validation. Wine compatibility is the baseline; Windows-only behavior is an additional target. Installed Windows Notepad is one WinUI integration test, not the compatibility target.

## Runtime boundary

Reuse pinned Wine's public guest COM and API behavior where possible: the DirectDraw and D3D frontends, resource and context identity, DXGI enumeration and swap-chain contracts. Make a browser backend for the required `wined3d` behavior. Carry the API-family selection explicitly from the DDraw/D3D8/9 entry points or the DXGI factory; do not overload Wine's process-global renderer setting. Wine Direct2D can use D3D10.1/DXGI, so it belongs on the modern route. Keep Execute's existing window broker and DirectComposition implementation; no Linux guest or Vulkan runtime is required for either browser backend.

Use a small versioned renderer-worker protocol, based on the separation in WebWindows and Berrry Wine but not their guest-memory ABIs. Share resource allocation and lifetime, uploads/copies, synchronization, and presentation. Keep backend-specific draw, pipeline, and capability records where semantics diverge; do not let WebGL2's common denominator constrain WebGPU. Keep the API-specific state machines in the frontends. Translate legacy fixed-function state into shader variants instead of forwarding the Win32 call surface to the browser.

- Use typed, generation-checked handles scoped to a guest device/backend. Command batches carry ordered sequence numbers; records reference renderer handles and bounded staging spans, never guest pointers cast to JS or truncated to 32 bits. Validate x86 and x86-64 guest memory at the bridge. Transfer or share staging memory independently of guest address space.
- Keep the per-device execution order through uploads, GPU writes, presentation and destruction. Only operations requiring a synchronous result (for example staging `Map`) wait on completion, in guest workers, not on the browser UI thread. Define queue backpressure, loss/reset, and invalid-resource errors. Distinguish stale handles and lost devices from unsupported capabilities.
- DXGI swap-chain presentation and DirectComposition consume surfaces from the owning renderer. Keep same-backend presentation GPU-resident; GDI/CPU surfaces upload dirty regions. Cross-backend resource sharing is not transparent in the initial design. If needed, implement an explicit, measured bridge; do not silently make every DComp commit go through CPU readback.

## DirectComposition in the browser

The desktop launch path lazily creates a WebGPU compositor per process group.
It draws from the same ordered scene as Canvas. The browser thread owns the
device and the presentation surface. Standalone DXGI shares the presentation
device for direct texture access. Packaged XAML hands over CPU-backed tiles,
so the compositor uses its own WebGPU device. Losing that device lets Canvas
repaint while the guest continues drawing. Loss of the guest D3D11 device
itself still requires application recovery. Shader translation runs in a
separate worker.

- Preflight the whole target before encoding. The current path supports
  translated sprites at integer positions, source-over opacity, nested
  rectangular scissors and the recognized acrylic graph. Canvas handles
  unsupported frames, initialization and device loss. A lost device retires
  for the rest of the process group.
- Upload immutable premultiplied BGRA snapshots directly and import mutable
  Canvas sources each frame. Bound the working set to 1,024 draws and
  16 megapixels per plan. Reuse textures, views and bindings across frames.
- Sample the already painted target, reduce the backdrop, blur horizontally
  and vertically, then blend the bound colors, wrapped noise and mask in one
  pass. Large blurs use quarter resolution along each axis. This approximates
  the Canvas blur and can differ by a few channel levels.
- Submit once per repaint. Present the WebGPU OffscreenCanvas to the existing
  window with a single Canvas draw. Execute does not map the result to CPU
  memory. Browser-internal copies are implementation dependent.

The preview passes immutable GPU textures to the compositor in painter order.
WARP and GDI supply browser-visible snapshots.

## Shader translation

Keep a backend-neutral compiler boundary but separate the compiler paths:

- **WebGL2:** translate legacy fixed-function and D3D8/9 bytecode to GLSL ES. Berrry Wine is a reference for batching and lowering; iridia is not a requirement for this path.
- **WebGPU:** use iridia as the initial candidate to turn DXBC SM4/5 into WGSL. Start with executed VS/PS cases and then CS. Parsing a shader or lifting a stage is not evidence that browser WGSL runs it. Treat DXIL and later stages as separate milestones.

Use versioned `reflect` and `compilePipeline` operations so the renderer can allocate bindings before emission. Negotiate the ABI and compiler hash at startup, and keep compiler internals (including Naga IR) out of the wire format. Pipeline compilation takes bytecode and entry points plus the specialization needed to emit equivalent code: matched interstage I/O, binding layout, resource/view types and formats, target limits, bound constant-buffer sizes when they affect output, and explicit emulation flags. It returns WGSL, reflection/layout data and structured diagnostics (malformed, unsupported, translation failure). Keep guest ownership and GPU execution outside the compiler. Cache front-end decoding independently where useful, then shader variants by bytecode hash + canonical specialization + compiler revision. Coalesce same-key pending work and cache WebGPU pipelines separately per device, including their fixed state and target formats. Prewarm known pipelines and preserve command ordering on a first-use miss without blocking the browser thread. Subsequent cache hits do not retranslate.

Keep guest validation synchronous. [CreateVertexShader](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11device-createvertexshader), [CreatePixelShader](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11device-createpixelshader), and [CreateInputLayout](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11device-createinputlayout) can validate without returning an object: valid calls with a null output return `S_FALSE`. Test valid/null, malformed and wrong-stage input, and confirm no GPU pipeline is created. Defer only binding-dependent WGSL specialization and GPU pipeline compilation. Lazy loading must not move guest-visible shader validation to the first draw.

Build and test the compiler as a separate, lazy-loaded Wasm artifact. Pin source revision, Rust toolchain, lockfile, interface version and artifact hash. The ordinary Execute build consumes pinned artifacts and does not install Rust. Before distributing one, review iridia's GPL-3.0-or-later requirements and document the corresponding source, wrapper, build instructions and notices for what ships. A separate Wasm file is a build boundary, not a license exemption. Do not add an unpinned remote binary or vendor an uncleared bridge.

## First implementation and acceptance gates

1. **Resource and presentation contract:** one backend-neutral guest test for typed texture creation, copy/upload with odd pitches and high x64 addresses, generation/lifetime validation, and present. Add a real DXGI/DComp interop test using the same texture identity. Verify pixels before and after commit; do not claim public D3D support from a private fixture.
2. **Two vertical slices:** a D3D9 guest PE draws textured geometry and presents in WebGL2; a D3D11 guest PE draws with iridia-translated DXBC VS/PS and presents in WebGPU. Both go through the real guest frontends. Test a mismatched VS/PS semantic order and different VS and PS buffers at slot zero. Verify actual image/readback, not just successful resource creation. Separately confirm that disabling WebGPU does not affect the D3D9 route.
3. **Grow by feature family:** compare HRESULTs, pixels and readbacks against the same pinned Wine revision. Cover input formats, binding hazards, instancing, depth/stencil, blending, MRT, staging readback, ordered submissions, and multi-window resize before claiming general support. Extend to D2D and the Notepad WinUI scene, and keep independent D3D9 and D3D11 application tests. Add GPU measurements on real adapters; software WebGPU/WebGL CI is a correctness signal, not a performance benchmark.
4. **Measure shader costs separately:** lazy download/init, new-variant translation and pipeline compilation, warm cache hits, and execution time of generated shaders. Measure the emitted Wasm artifact as well as its dependency graph; the DXBC lifter's Naga dependency is distinct from the WGSL writer. Use the same Wine DXBC cases for all candidate compilers and compare real results as well as validation. Keep export counts separate from behavior test passes.

## References

- [WebWindows: Direct3D on WebGPU](https://github.com/Glavin001/WebWindows/blob/5c845c1b45659cfb5ed00a0da5d3870025c022f3/docs/d3d-webgpu.md): state translation, renderer-worker ownership, batching, and D3D11 scenes. The pinned Wine integration is D3D8/9; its D3D11 renderer scenes are not an integrated D3D11 guest frontend.
- [Berrry Wine: GPU stream v2](https://wine-assembly.berrry.app/docs/gpu-stream-v2.html) and [Direct3D backend ledger](https://wine-assembly.berrry.app/docs/direct3d-dual-backend-status.html): shared stream and real legacy WebGL coverage, not D3D11 equivalence.
- [iridia](https://github.com/Kalmarv/iridia): shader lifting, pipeline-aware WGSL generation, and staged support limits.
- [D3D feature levels](https://learn.microsoft.com/en-us/windows/win32/direct3d11/overviews-direct3d-11-devices-downlevel-intro), [WebGL2](https://registry.khronos.org/webgl/specs/latest/2.0/), [WebGPU](https://www.w3.org/TR/webgpu/).

## DirectWrite

AMD64 packaged launches, D3D11 preview launches and guests with registry value enumeration use `directwrite/dwrite.dll`. Wine builds the font collection from the guest registry, reads installed files through guest file mappings, shapes text and manages layout. FreeType 2.14.1 runs in the same PE and rasterizes memory faces. Execute retains its compact registered-font provider for standalone guests without these services.

The host must expose the Fonts registry key and the files it names. The engine does not bundle Windows fonts. The WinUI adapter selects static faces for weight, width and italic/slant requests. Arbitrary variable-font interpolation, network font downloads and some newer font-set methods remain unsupported. The private XAML locale interface currently uses the primary language from the requested list.

Initialize the pinned source with `git submodule update --init vendor/freetype`. Portions of this software are copyright © 2025 The FreeType Project (https://freetype.org). All rights reserved. The distribution includes its license in `directwrite/FTL.TXT`.
