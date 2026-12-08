# Private AMD64 D3D9 → WebGL2 proof

Run against a compatible built Execute runtime, from the source checkout:

```sh
ZIG=/path/to/zig CHROME=/path/to/chromium \
  node lib/tests/fixtures/d3d9-webgl2/check.mjs /path/to/built-execute
```

The probe builds its own private AMD64 `d3d9.dll` exporting only
`Direct3DCreate9`, with exact SDK `IDirect3D9` and `IDirect3DDevice9`
vtables. It is not installed or loaded by the regular runtime. The accepted
device profile is one 11×7 windowed `X8R8G8B8` back buffer in the browser
test, default adapter, HAL selector plus software vertex processing, DISCARD,
immediate Present, no depth or MSAA. The fixture uses actual WebGL2;
the HAL selector here does not advertise hardware or D3D9 caps. The default
test browser backend is SwiftShader and its output does not measure hardware
acceleration performance.

The PE uses actual COM QI/AddRef/Release and owning factory identity,
target Clear, BeginScene/EndScene, the fixed-function
`D3DFVF_XYZRHW | D3DFVF_DIFFUSE` with `D3DCULL_NONE`, one
`DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, bytes, 20)`, and Present.
Only finite pretransformed vertices with RHW=1 are supported. The optional
backend maps the supported FVF to a fixed GLSL ES 3.0 program (D3D9 integer
pixel centers, top-origin guest rows, packed color channel swizzle). This
does not enable general D3D9 shader bytecode, render states, or swap chains.

A separately granted fixture-only v3 of the existing graphics gate copies
the exact 60-byte input after its target and guest pages are checked. It
does not expose a guest address to JS rendering. The renderer uses its
existing owned RGBA8 texture, normal submission sequence, canvas blit, and
GPU fence, with no `readPixels` or software presentation. The test samples
the actual browser compositor output: a blue frame at the initial size and no newly
presented frame while the triangle is staged, then an asymmetric triangle
and undrawn red background after Present. It forces a real `WEBGL_lose_context` and checks
that native cooperative-level, Clear, and BeginScene report
`D3DERR_DEVICELOST` with no new submissions. This path does not implement general HWND/swap-chain integration.

SDK behavior is informed by pinned Wine 11.23 `dlls/d3d9/d3d9_main.c` and
`device.c`; this is not a port of full Wine D3D9 or native Windows parity.

Private v3 presentation uses the exact authenticated guest HWND/PID/TID and its retained
compositor surface, not a detached visible renderer canvas. The WebGL worker blits into
an internal OffscreenCanvas and transfers a fenced ImageBitmap; JS does not read GPU pixels.
A genuine guest WM_SIZE resizes the first client from 11×7 to 19×13 while retaining
the same 11×7 source. Present captures the destination extent and rejects changes during
its asynchronous snapshot; a deterministic fixture bitmap mutation checks the rejection.

The opt-in SDK Reset supports the existing windowed DISCARD/X8R8G8B8 profile on the
same authenticated HWND only. The renderer allocates a real replacement texture,
then synchronously verifies the original surface and dimensions before swapping to
a fresh token. Rejects keep the previous texture and leave the SDK parameters
unchanged; success normalizes size, format, and count and clears the fixture draw
state without Present. No default-pool resources outside the private backbuffer,
fake device-loss recovery, D3D9Ex, or general D3D9 support is implied.
