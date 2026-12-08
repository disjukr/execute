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

## Dedicated compiler and renderer Workers

Append `--workers` to the same Chromium command to run the separate
Worker fixture. It takes the above exact Wasm bytes explicitly and refuses
a digest mismatch before instantiating. Compiler and renderer share a
private `MessagePort`; the page may request DXBC translation and draw from
an installed slot, but cannot submit WGSL directly to the renderer. This
isolates roles inside a trusted test page, not a security boundary against
same-origin JavaScript. No production bootstrap or guest gate owns it.

The compiler allows one operation through the renderer acknowledgement,
caps each input stage at 1 MiB and the Wasm result at 2 MiB, and translates
using the compiled register locations for the specific tested cases. Both
workers verify the predetermined binding plan. The renderer also bounds
itself to two immutable slots and one operation in flight, checks device
limits before pipeline creation, and uses explicit bind-group visibility
and buffer sizes (not WebGPU auto-layout). Tests reject a corrupted
compiler, uninitialized/overlapping requests, invalid shader size or stage,
wrong binding plan, direct shader injection, a duplicate slot, and drawing
with invalid parameters or on a disposed renderer.

All three draws take place on the renderer's WebGPU device: depth-pass red,
depth-reject clear, and green/red Wine MRT. The existing WebGPU backend
snapshots each render attachment on that **same GPUDevice**. The test
counts four GPU texture copies and four transferable image bitmaps,
rejecting readback/mappable buffers inside the renderer. Only the test page
reads copied bitmaps to check every pixel. This does not prove physical
zero-copy, hardware throughput, WinUI, or native Windows parity.

The next step toward genuine public D3D11 device creation is Wine-derived
device/context/resource identity with an independently verified profile.
That needs compatibility tests beyond this pipeline: required formats and
usages, resource/draw/depth/blend and shader/stage interoperability,
per-stage resource mapping, synchronization, and loss/HRESULT behavior.
DComp must return a same-device public `ID3D11Texture2D` for the WinUI
update path. This fixture alone cannot advertise even a lower D3D feature
level.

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

## Standalone shader modules and checked input layout

Use a separate local artifact for individual vertex/pixel stage reflection.
After a temporary-directory reset, rebuild with these paths on Linux x86-64
and an existing Rustup installation (its `cargo` proxy must support
`+1.99.0`):

```sh
fixture=/tmp/execute-iridia-tooling
mkdir -p "$fixture/source"
git -C "$fixture/source" init
git -C "$fixture/source" fetch --depth=1 https://github.com/Kalmarv/iridia.git d4a25e28c36092a8c4a665ae656584399d30fee2
git -C "$fixture/source" checkout --detach FETCH_HEAD
export RUSTUP_HOME="$fixture/rustup" CARGO_HOME="$fixture/cargo"
rustup toolchain install 1.99.0 --profile minimal --target wasm32-unknown-unknown
node lib/tests/fixtures/iridia-webgpu/build.mjs "$fixture/source" "$fixture/stages-bounded.wasm" --stages
EXECUTE_WEBGPU_SOFTWARE=1 CHROME=/path/to/chromium \
  node lib/tests/fixtures/iridia-webgpu/check.mjs "$fixture/stages-bounded.wasm" vendor/wine/dlls/d3d11/tests/d3d11.c --stages
```

The pinned Rust build embeds some absolute source and crate-cache paths in
panic locations even after stripping. In particular, changing
`$fixture/source` or `CARGO_HOME` can change the SHA-256 without changing the
code or memory cap. Reproduce from the paths above rather than replacing
the trusted digest. The output path is not embedded; choose a fresh output
file when rebuilding. Once the locked dependencies have been fetched,
`EXECUTE_CARGO_OFFLINE=1` can be set for additional builds.

This optional artifact was 1,054,861 bytes, SHA-256
`76fd5151bb407c71e3f9b503e049c4110641f90b39b655c9d31bff9112f6e1f9`,
with a 32 MiB linear-memory ceiling. It has the same pinned sources,
standalone lockfile, and non-distribution policy as the pair experiment.
The standalone stage builder overrides Cargo's inherited compiler flag
sources for its build subprocess. See [Cargo's flag precedence][cargo flags].
Global `RUSTFLAGS` and
`CARGO_ENCODED_RUSTFLAGS` otherwise beat target config and can silently erase
the Wasm link memory limit. The builder now checks the exact declared
`0x200`-page maximum and pinned digest before producing an output file.
Normal Execute does not invoke the standalone builder and does not require
Rust. Run the policy tests without Rust:
`node --test lib/tests/fixtures/iridia-webgpu/stage-artifact.test.mjs`.
The test admits at most 64 KiB per stage and bounds the returned text
and metadata. Only the digest-verified compiler Worker may send a
translation directly to the renderer. The page's separate control port
cannot supply WGSL.

The compiler reports original DXBC semantic name/index, scalar/lane
width, source register/masks, and role before Iridia's preparation
passes. The fixture then creates genuine WebGPU shader modules and
validates complete zero-binding pipelines using the existing renderer's
exact owner token and GPUDevice. It accepts one explicit SDK-shaped
`POSITION0` float4 (DXGI format 2, vertex slot 0, offset 0, step rate 0)
as WebGPU `float32x4` with a 16-byte stride. One layout works with two
different Wine VS bytecodes whose original input signatures agree:
`test_create_input_layout::vs_code` and `draw_quad_vs_::default_vs_code`.
The standalone `test_render_a8::ps_code` supplies the real compiled
resource-free fragment stage. Layout validation deliberately rejects
type widening, alternate placements and unsupported descriptor shapes,
rather than claiming full Direct3D input-layout compatibility.

The fixture checks correct owner/kind and recycled handle generation,
and rejects shader use after actual GPU loss and GPU replacement. It
does not add guest shader objects, public Create* methods, a Draw path,
signature-only DXBC input, or a feature-level claim. These are pipeline
validation assertions, not pixel or native Windows conformance tests.

[cargo flags]: https://doc.rust-lang.org/cargo/reference/config.html#buildrustflags
