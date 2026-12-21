# DXBC and WebGPU checks

These probes use Execute's [SM4/5 translator](../../../browser/graphics/sm4.js)
and the pinned Wine D3D11 test source in `vendor/wine`. Source extraction
checks the Wine revision and reads the embedded test programs at run time.
The repository contains no copied application shaders.

Set `CHROME` to a Chromium executable with WebGPU and run from the repository
root with Node.js. Each probe starts a temporary browser profile and a local
HTTP server. Use `EXECUTE_WEBGPU_SOFTWARE=1` to check the software adapter.

```sh
node lib/tests/fixtures/dxbc-webgpu/check.mjs
node lib/tests/fixtures/dxbc-webgpu/check.mjs --workers
node lib/tests/fixtures/dxbc-webgpu/check.mjs --stages
```

- The default check keeps vertex and pixel `b0` independent. Moving the
  triangle behind the depth plane preserves the clear color. The reordered
  `COLOR` signatures link by register and produce green in target 0 and red
  in target 1. Instruction checks write to `rgba32uint` attachments and
  compare all four raw words, including both results of paired arithmetic.
  A 4x MSAA pass checks sample indices, coverage masks, front faces and
  depth writes against resolved pixels.
- `--workers` sends DXBC to a compiler worker. Only a private port can
  publish the result to the WebGPU renderer. The page checks all pixels of
  the four transferred snapshots and the renderer's copy and readback counts.
- `--stages` tests individual shader modules, layout reuse, invalid input,
  foreign handles, slot generations and device loss on the graphics worker.
  Its test triangle has a single float4 position attribute.

The [SDK probe](../dcomp-browser-texture/README.md) exercises the guest COM
objects, shader and input layout creation, and actual D3D11 draws. Its
`--shader-fixture`, `--binding-fixture` and `--draw-fixture` options use this
same translator. The regular browser runtime loads its worker from
`assets/d3d11/dxbc-worker.js` with the adjacent translator module.
