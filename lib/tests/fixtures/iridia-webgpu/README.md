# Standalone Iridia / WebGPU experiment

This intentionally does not add Iridia, Rust, a crate, a generated shader,
or a Wasm binary to the ordinary Execute runtime/build. The small original
wrapper and lock file here support a local-only experiment. The build
requires an exact, clean checkout of [Iridia d4a25e28], Rust 1.99.0 and the
`wasm32-unknown-unknown` target. It builds with the standalone dependency
lock and writes the result **outside** the Execute checkout:

```sh
node lib/tests/fixtures/iridia-webgpu/build.mjs /tmp/iridia-source /tmp/iridia-probe.wasm
EXECUTE_WEBGPU_SOFTWARE=1 CHROME=/path/to/chromium \
  node lib/tests/fixtures/iridia-webgpu/check.mjs /tmp/iridia-probe.wasm vendor/wine/dlls/d3d11/tests/d3d11.c
```

Set `CARGO` to an isolated Rustup cargo executable if desired. Set
`EXECUTE_CARGO_OFFLINE=1` once the locked packages are already cached.
`EXECUTE_WEBGPU_SOFTWARE=1` is optional, used for the Chromium SwiftShader
correctness fixture. It is not a physical-device performance number.

The test reads real, source-paired SM4 DXBC objects from the local pinned
[Wine 11.23 graphics tests], with an exact source hash. Nothing copies
them into Execute or distributes a shader library. The authored test
harness uses raw DXBC → standalone Wasm → unchanged generated WGSL →
Chromium WebGPU. It checks compilation diagnostics and draws/readbacks:

- `draw_quad_z_` vertex and `draw_color_quad_` pixel both use D3D register
  `b0`. The test assigns distinct WebGPU bindings 16 and 0. With independent
  vertex depth and pixel color, z=0.25 draws red and z=0.75 preserves the
  background in a pass cleared to z=0.5. Swapped shader stages and truncated
  DXBC are refused.
- `test_shader_stage_input_output_matching` reorders the pixel shader's
  COLOR inputs. Wine's pinned test expects RGBA render targets **green,
  red**. With Iridia's semantic-name `Pipeline::feeds`, Chromium draws
  **red, green**. With the compiled register locations and no semantic
  re-link, it draws **green, red**. This records the differential against
  Wine's checked-in expected pixels, not a fresh native Windows run.
  It does not mean independent location assignment is safe for every
  shader: a production policy must preserve compiled register/lane
  compatibility, type and interpolation, and be exercised on wider cases.

The observed stripped release Wasm was 1,046,357 bytes (324,077 bytes
gzip -9, SHA-256
`a08aa89e74f12b49583e10b49c6a8f93ca4d0ae7802ffb481e6c2e7cc82102bf`).
This demonstrates feasibility for the specific used graphics stages and
data, not D3D11 device support, feature-level conformance, or broad shader
parity. The experimental binding plan is limited to this uniform fixture
and is not a general resource allocator.

Iridia upstream is GPL-3.0-or-later; source notices and corresponding
source/build obligations, including the wrapper and pinned dependencies,
must be addressed before distributing any linked release artifact. A
separate Wasm file is not a license exemption. No such artifact, dependency
or nightly toolchain is shipped by this change.

[Iridia d4a25e28]: https://github.com/Kalmarv/iridia/tree/d4a25e28c36092a8c4a665ae656584399d30fee2
[Wine 11.23 graphics tests]: https://gitlab.winehq.org/wine/wine/-/blob/6a4bd25bb98dd0a840bef4a5ee8e8f4e07f3a987/dlls/d3d11/tests/d3d11.c
