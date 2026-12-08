# Opt-in Wine DXGI enumeration frontend

This builds a separate AMD64 PE; it is not installed by Execute's default
build or loader. The fixture creates a real WebGPU worker device and gives
the guest an explicitly scoped adapter snapshot before creating a factory.
Only the backend's generic software/unspecified classification and a locally
generated LUID are used. No raw GPU adapter identifier, PCI IDs, driver
version, physical monitor, or memory quantities are inferred or exposed.
On actual WebGPU fallback, DXGI reports `DXGI_ADAPTER_FLAG_SOFTWARE`.

The implemented interface boundary is `CreateDXGIFactory` /
`CreateDXGIFactory1`, `IDXGIFactory[1]` and `IDXGIAdapter[1]`:
enumeration, descriptors, canonical IUnknown, factory parent and lifetime,
private raw data and retained COM data, and generation-based `IsCurrent`.
Removing the active adapter invalidates old factory snapshots without
releasing their adapters. The opt-in configuration hook is private and
currently driven by the test; there is no automatic guest device-loss or
hot-plug notification. Newer factory/adapter interfaces, swapchain, DXGI
device, feature levels, output and window association are not advertised.
Unsupported operations return errors, not fabricated successful objects.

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
