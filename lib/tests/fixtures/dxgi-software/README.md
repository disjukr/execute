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
fills its bytes with the explicit fixture uploader, then clears a later
dirty rectangle through the typed view. Chromium asserts real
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
