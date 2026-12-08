# Public AMD64 D3D11 / DirectComposition contract

This opt-in browser fixture exercises the real public interfaces and does not
bundle or register a replacement D3D11 implementation. Compile the AMD64 guest
with Zig; run it under Chromium with the matching Execute runtime:

```sh
ZIG=/path/to/zig CHROME=/path/to/chromium \
  node lib/tests/fixtures/d3d11-dcomp/check.mjs path/to/runtime-build
```

The strict test must show the [Windows App Runtime] brush in the real guest
window: `D3D11CreateDevice(WARP, BGRA, default feature levels)`, a single
D3D11/DXGI device identity, `DCompositionCreateDevice3` with that renderer,
and `BeginDraw` returning an actual `ID3D11Texture2D`. The texture's
`ID3D11Resource` controlling IUnknown, actual owning device and immediate
context are checked before updating the 1×1 box at the returned offset.
Chromium checks that the background remains blue through UpdateSubresource
and EndDraw and that only the intended pixel becomes (170, 17, 68) at Commit.
A wrong HRESULT, missing API, copy at the wrong atlas offset, dummy context,
non-atomic commit or merely returning success cannot pass the test.

The current runtime has no `d3d11.dll`. Strict mode identifies that as guest
exit 101 rather than reporting graphics support. To verify that exact
baseline (including no canvas), append `--expect-unavailable`. This option
is not the acceptance test. No physical GPU, Microsoft DLL, or Windows
machine is required to verify the baseline. The strict pass has not been
observed yet.

## Implementation boundary

- Preserve Wine's public COM objects: pinned Wine 11.23
  `dlls/d3d11/d3d11_main.c` routes creation into DXGI factory/device, the
  `dlls/d3d11/texture.c` Texture2D projection supplies GetDevice and DXGI
  interface identity, and `dlls/d3d11/device.c` owns the real immediate
  context. Do not promote the private software resource fixture to these
  IIDs or synthesize a feature level. Wine's WARP selection itself falls
  back to its hardware adapter; it is not Microsoft WARP.
- Add the browser-backed adapter under Wine's `dlls/wined3d` (based at
  `directx.c:wined3d_init` and its adapter ops), with modern selection scoped
  at `dlls/dxgi/factory.c`; do not repurpose the current no-3D adapter, whose
  draw/compute paths do no rendering. Build the AMD64 guest
  `d3d11`/`dxgi`/`wined3d` dependencies without Wine's Unix/WGL/Vulkan
  backends. This is distinct from implementing enough renderer behavior and
  validated capabilities for a public feature level.
- Bridge owned resource handles below wined3d's public Texture2D creation
  (`texture.c:wined3d_texture_create`) and command execution
  (`device.c:wined3d_device_context_update_sub_resource` queues the write; copy
  the validated byte span before releasing guest memory). The renderer must
  retain the texture until the upload, EndDraw snapshot, all consuming
  commits, and last submission fence retire. Do not return a host Windows
  object or accept arbitrary COM pointers as renderer handles.
- Execute's production `lib/wine/dlls/dcomp.c:make_device` deliberately
  rejects non-NULL renderer objects; the private fixture supplies real pixels
  but has no public D3D11 COM device. The new path should accept only a paired
  backend device identity and return that same backend's real update texture,
  commit a new ready texture/region atomically, and preserve the previous scene
  until completion. No mandatory per-frame CPU readback.

[Windows App Runtime]: https://learn.microsoft.com/windows/apps/windows-app-sdk/
