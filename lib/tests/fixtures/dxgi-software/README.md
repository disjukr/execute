# Guest software DXGI texture proof

Run with a built Execute runtime and Zig:

```sh
node lib/tests/fixtures/dxgi-software/check.mjs path/to/runtime-build
```

The script builds a freestanding AMD64 guest PE and runs it through Execute's
Wasm runtime. The fixture creates a CPU-backed, single-sample BGRA8 surface,
checks DXGI COM identity and ownership, and verifies uploads with padded pitch,
rectangle updates, mapping, and a copy that survives subsequent updates.
Rejected dimensions, bindings and interface requests are not treated as
success. This single-threaded test provider is not bundled or registered.

This is a texture-storage proof, not a WARP or D3D11 device. It does not provide
a public D3D11 feature level, render targets, shaders, or a swap chain. It
does not alter DirectComposition or draw pixels in a browser yet. The intended
boundary is a same-device renderable DXGI resource, with a copied region
acquired at EndDraw and published atomically with the visual transaction
on Commit. Browser composition must continue to show the prior pixels until
then, and a retained update texture must not mutate a published frame.
