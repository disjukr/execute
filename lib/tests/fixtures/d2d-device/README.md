# Direct2D device interoperability probe

From the repository root, run `node lib/tests/fixtures/d2d-device/build.mjs build/d2d-device`.
The build uses the Zig executable in `ZIG` when set.

Run the Direct2D executables on native Windows or as guests with the Windows host plugin.
The probes return 42 on success. Failure returns the failing HRESULT or an assertion code.
Console checkpoints identify the last successful stage when console output is available.

- `d2d-geometry.exe` creates a Direct2D Factory1 and verifies rectangle area with and without a transform.
- `d2d-lines.exe` compares each pixel of a memory DC with the expected solid and dashed strokes. It covers custom dashes, offset, line width and dash continuity across segments. To check the bundled Direct2D implementation and WebGPU coverage masks, set `EXECUTE_TEST_D3D11_PREVIEW=dc` and run `node dev/windows-host-exit.test.mjs --guest-probe build/d2d-device/d2d-lines.exe 42` with the Windows host test environment.
- `d2d-device.exe` also uses the WARP and BGRA device options from WinUI initialization. It enables D3D11 multithread protection, passes the DXGI device to Factory1, creates a Direct2D device context, draws into a DXGI surface, and checks BGRA pixels through a D3D11 staging texture.

The Direct2D executables passed on native Windows. In Chromium, the geometry probe passed and the device probe returned `0x887a0004` (`DXGI_ERROR_UNSUPPORTED`) from `D3D11CreateDevice` with the bundled DXGI.

## Guest WARP adapter

Run `node dev/windows-host-exit.test.mjs --guest-probe build/d2d-device/warp-kmt.exe 42`
with the Windows host test environment. This guest-only probe expects Execute's
software adapter and requires the local AMD64 System32 WARP driver. It checks
adapter, device, context and paging queue lifetimes, fence protection, WARP
node metadata, video memory counters, invalid handles and unavailable display
duplication. It also creates a software allocation with the WARP resource and
NT security sharing flags. The probe checks distinct allocation and resource
handles, the zeroed-allocation flag, and a zero share handle. It locks through
the allocation handle, verifies that resource destruction is blocked while
locked, and exports an NT handle after unlocking. The probe queries and opens
the shared resource and checks its 104 bytes of runtime data and 96 bytes of
allocation data. It opens the resource again after destroying the original,
checks that the reopened allocation retains the bytes written through the
original allocation, then closes the NT handle and verifies that further
queries and opens fail. Destroying the final resource invalidates its
allocation handle and releases the guest memory. The empty software submit
signals the start-permission event while leaving the completion event
untouched. The probe rejects invalid handles, auto-reset events and two
handles to the same event, including duplicates. It verifies that an invalid
completion event leaves the start-permission event unsignaled. This probe does
not create a Direct2D render target.
