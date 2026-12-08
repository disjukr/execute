# Private AMD64 graphics staging proof

Run with a matching Execute AMD64 build and Chromium:

```sh
ZIG=/path/to/zig CHROME=/path/to/chromium \
  node lib/tests/fixtures/guest-graphics-transfer/check.mjs path/to/runtime-build
```

Set `EXECUTE_WEBGPU_SOFTWARE=1` for correctness testing with Chromium
SwiftShader instead of a physical GPU. `EXECUTE_WINE_SOURCE` optionally selects
the same initialized local Wine checkout used by the runtime build.

The browser fixture opts its root AMD64 process into one private graphics
transfer operation. It uses the existing private `GuiRequest` gate. No
renderer worker starts on ordinary Execute launch, no new public entry point
is registered, and a child process cannot inherit the association. Only the
fixture creates and owns the renderer Worker, WebGPU device and canvas.

The AMD64 PE places an upload record and its pixel staging bytes above 4 GiB.
The staging range crosses two separately committed pages and contains a
padded nine-byte row pitch. The probe first verifies denial with no provider
and from a child with a provider on its parent. It checks a bad version,
unreadable record, arithmetic/length errors, impossible address, and a
source with an unreadable second page. It then uploads from read-only pages.

The guest bridge checks the entire descriptor and all source pages for guest
read permission before allocating/transferring a bounded byte copy. The
worker receives the format implied by the fixture's version, dimensions, row
pitch and owned bytes, not a guest virtual address, mapping or heap reference.
Readback and the final four DOM canvas pixels verify row order, color channel
order, copy lifetime and an actual renderer completion fence. Verification
readback is separate from GPU-only presentation.

This is not a public Wine D3D11/DXGI integration or feature level. The separate
`d3d11-dcomp` test is the public API acceptance contract.
