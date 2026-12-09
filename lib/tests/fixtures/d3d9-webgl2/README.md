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
state without Present. No fake device-loss recovery, D3D9Ex, or general D3D9
support is implied.

The opt-in SDK vertex-buffer path adds stream 0 only: `D3DPOOL_DEFAULT`,
`D3DUSAGE_WRITEONLY`, size 60 bytes–64 KiB (4-byte aligned), full-buffer
`Lock` with flags 0, and `Unlock` snapshots through a checked guest copy.
FVF 0 or the supported XYZRHW|DIFFUSE is accepted as buffer metadata; actual
draws still require the device's exact FVF and cull state, one triangle list,
20-byte stride, and a bounded 4-byte-aligned offset and start vertex.
No indexed/multistream draws, partial locks, DISCARD/NOOVERWRITE, resource
sharing, additional pools, or public/default routing are implemented.

Creation reserves a guest staging allocation; first successful Unlock
allocates a real WebGL buffer. A later Unlock atomically replaces the
retained GPU buffer only after the same HWND/device scope is rechecked.
DrawPrimitive uses the same retained GPU resource across draws without
uploading again. Guest pointer and device checks precede traversal, and
the worker checks typed ownership and the exact selected vertex span
before recording. The stream owns an internal pin, independent of the
external COM ref that holds the parent device, so the last external ref
may be released and later reacquired without a cycle. A live external
default-pool buffer prevents the fixture Reset; when only its internal
pin remains, successful Reset retires the binding and old GPU resources.
In addition to the HWND pixels, the harness checks worker allocation
counts and exact AMD64 QI/GetDesc/GetDevice/GetStreamSource behavior.


The private indexed path uses a separate SDK `IDirect3DIndexBuffer9` and
retained WebGL2 `ELEMENT_ARRAY_BUFFER`, with its own typed allocation and
retirement identities. It permits `INDEX16`, write-only default-pool
6-byte–64 KiB even-sized buffers, full flags-0 Lock/Unlock and one
`DrawIndexedPrimitive(D3DPT_TRIANGLELIST,…,1)`. Selection and drawing use
the matching stream-0 vertex buffer, the device's existing FVF/cull
profile and the current authenticated HWND. This profile does not expose dynamic lock flags or other indexed primitive modes.

The guest preflights the exact window/target and both typed buffer IDs
before copying the 20-byte draw request. The server independently checks
the signed base, declared vertex range and start element against the
retained byte extents. The renderer then validates the three actual
INDEX16 values and only their selected FVF vertices. WebGL2 has no core
base-vertex call; applying the signed shift to the vertex attribute
origin preserves the actual GPU index buffer where that origin is
representable. Negative or otherwise invalid origins are rejected, not
rebased through CPU-generated vertices or DrawUP. Repeated draws need
no reupload. Window publication still requires fenced Present.

The AMD64 proof compares distinct pixel regions from a reordered indexed
triangle and a replacement index buffer while the vertices stay unchanged.
It also covers COM Get/Set identity, lock exclusion, stale/type/protection
failures, native default-buffer Reset blocking and both bindings'
retirement, and genuine WebGL context loss. SwiftShader is a correctness
test backend, not a device performance measurement.


A second disabled-by-default fixture setting explicitly admits
`D3DFMT_INDEX32`. The AMD64 SDK checks the owning WebGL2 renderer before
allocating staging; lack of either permission or the renderer capability
returns `D3DERR_NOTAVAILABLE` and never traverses a guest upload pointer.
An INDEX32 resource uploads 12–65,536 bytes in exact 4-byte units, retains
its format on replacement, and uses WebGL2 `UNSIGNED_INT`. The format is
never inferred from the length, and a caller cannot reuse a live resource
ID with the other index format. INDEX16's routes remain separately testable.

The viewport fixture still caps vertices at 64 KiB with 20-byte stride,
so this change supports applications that *encode* small meshes with
32-bit elements, not larger indices than the current vertex resources can
contain. The GPU path validates the full element value against the selected
vertices and the real context limit, and rejects WebGL2's fixed primitive
restart sentinel rather than introducing a hidden restart. The tests retain
and draw both index widths, including signed base, tight packed stride, a
non-zero start element, and rejection of 0x10000 that would become 0 if
truncated to 16 bits.

Additional opt-in and unsupported cases:

```sh
node lib/tests/fixtures/d3d9-webgl2/check.mjs BUILD --index32
node lib/tests/fixtures/d3d9-webgl2/check.mjs BUILD --index32-disabled
node lib/tests/fixtures/d3d9-webgl2/check.mjs BUILD --index32-no-capability
```


The separate indexed triangle-strip fixture setting admits
`D3DPT_TRIANGLESTRIP` with 1–16 primitives, using an existing retained
INDEX16 or independently granted INDEX32 resource. The private worker
checks both typed owners before reading the draw packet, then checks the
entire exact `PrimitiveCount + 2` element span and declared signed-base
vertex range. The renderer independently validates all selected
indices and vertices before drawing. An index equal to the WebGL2 fixed
primitive-restart sentinel is rejected, not interpreted as an implicit
restart. WebGL2 records a real `TRIANGLE_STRIP` draw; the path never
converts it to a triangle list or uploads the indices per draw.

Both widths are tested on the same genuine guest HWND, including a
nonzero start, negative base, both visible triangles, unchanged
surroundings, and retained resource and Reset behavior. Disabled guest
permission and missing Worker capability are distinct negatives, neither
reads draw payload memory, and both keep the existing triangle list.
This adds neither unindexed strips nor broader caps or default routing.

```sh
node lib/tests/fixtures/d3d9-webgl2/check.mjs BUILD --strip
node lib/tests/fixtures/d3d9-webgl2/check.mjs BUILD --strip32
node lib/tests/fixtures/d3d9-webgl2/check.mjs BUILD --strip-disabled
node lib/tests/fixtures/d3d9-webgl2/check.mjs BUILD --strip-no-capability
```

### Opt-in scissor state

Run `check.mjs BUILD --scissor`, then `--scissor-disabled` and
`--scissor-no-capability`. The pinned Wine D3D9 `device.c` getters/setters
and `tests/{device,visual}.c` establish a disabled initial state, a RECT
covering the backbuffer (including after Reset), and scissor affecting
`Clear` as well as draws. The fixture implements SDK `Set/GetScissorRect`
and `Set/GetRenderState(D3DRS_SCISSORTESTENABLE)` respectively. DWORD
readback is exact; nonzero enables testing, and the RECT getter returns the
raw signed exclusive-edge rectangle, not the clamped effective clip.

Private v3 opcode 16 queries its owning provider with zero width. A mutation
has width and protected span length exactly 20 and carries a LE Boolean
word then signed RECT coordinates. The process and owning renderer must
both opt in, and the live HWND/backbuffer identity is checked before opening
that span. The server forwards only validated values. This is not a public
capability, additional viewport/depth support, or a D3D9 driver API.
The renderer holds state on the exact live texture, clamps coordinates to
it, then scopes WebGL scissoring around each actual legacy Clear/draw.
Its intermediate stores guest top row at GL Y=0, so it doesn't invert Y
until Present, and unrelated Clear/copy/Present remain unclipped.

The AMD64 proof checks asymmetric clipped indexed list/strip pixels on the
actual guest HWND, clamped and empty RECTs, a clipped Clear, denied foreign
pointer/target and disabled/no-capability cases, rollback on rejected Reset,
and a larger successfully Reset backbuffer painted without scissor. A
second real renderer checks same-context target isolation, copy, and typed
and retired-identity failures. No CPU readback is part of presentation.

### Opt-in viewport state

Run `check.mjs BUILD --viewport`, `--viewport-disabled`, and
`--viewport-no-capability`. SDK `SetViewport` and `GetViewport` use the
exact `D3DVIEWPORT9` ABI. This color-only XYZRHW profile accepts only
positive, target-contained integer rectangles and the default depth range
[0, 1]. Other depth ranges return NOTAVAILABLE, not success without a
depth path. The viewport defaults to the whole backbuffer, survives an
HWND resize unchanged, and is reset to the dimensions of the newly
committed backbuffer. A rejected Reset preserves the current state.

Private v3 opcode 17 separately queries the owning renderer with zero
width or commits a protected, exact 16-byte LE unsigned {x,y,width,height}
state. The server attests the live HWND/backbuffer before copying guest
bytes, rejects out-of-bounds/zero/overflow rectangles, and forwards only
normalized values. The Worker validates them for the real texture again.
WebGL uses the scoped viewport with a matching inverse XYZRHW mapping
(pinned Wine `wined3d/glsl_shader.c`), so pretransformed vertices stay
at their original target pixels instead of moving or scaling. Clear obeys
the intersection with an enabled scissor (pinned Wine D3D9
`tests/visual.c`); Present, generic copy and other texture targets are
not clipped by stored viewport. No public feature or new default route.

The AMD64 fixture draws true indexed triangles and a strip on the real
HWND. Off-center sample sites distinguish clipping from an incorrectly
rescaled/translated triangle and distinguish viewport+scissor intersection
from either clip alone. After real WM_SIZE changes the HWND from 11×7
to 19×13, the same indexed strip draws a second color from the already
uploaded buffer without changing viewport/scissor or Reset. The resized
HWND gets a scaled snapshot of the still-11×7 backbuffer; differentiated
interior, viewport-only, scissor-only and sibling pixels catch stale or
unclipped draws. A real UP draw after successful Reset lands wholly in
the newly exposed part of the 19×13 backbuffer, beyond the old viewport
and scissor. Opposite sides of the triangle edge and a sibling window
remain distinct, including after device loss retains that frame. The
fixture also covers rejected Reset, invalid owner/guest span and
same-context isolation across several textures. No CPU readback is part
of rendering or presentation.

### Primary target color-write mask (opt-in)

```sh
node lib/tests/fixtures/d3d9-webgl2/check.mjs BUILD --color-write
node lib/tests/fixtures/d3d9-webgl2/check.mjs BUILD --color-write-disabled
node lib/tests/fixtures/d3d9-webgl2/check.mjs BUILD --color-write-no-capability
```

The AMD64 guest exercises SDK `SetRenderState/GetRenderState(D3DRS_COLORWRITEENABLE)`
through a separate private raster-state v4 request. The ordinary v3 commands
stay unchanged. Both the process fixture flag and the WebGL2 worker capability
are required. No ordinary capability, additional render target, or new swap-chain
format is advertised.

An X8R8G8B8 HWND stays opaque. The D3D9 state retains all four documented flags
(default `0xf`), while drawing can change only the enabled RGB channels. Clear
ignores the write mask, a failed Reset preserves it, and successful Reset
restores the default and retires the prior target generation. A real loss must
reject Get/Set without altering the last published frame. The worker delays
only its async notification during one Get, proving the owning renderer
replies with device loss before the client knows; later Get/Set exercise the
normally notified path. Browser assertions
check the rendered HWND and a second texture in the same GL context, not just
the discrete state values.
