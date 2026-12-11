# Direct2D device interoperability probe

From the repository root, run `node lib/tests/fixtures/d2d-device/build.mjs build/d2d-device`.
The build uses the Zig executable in `ZIG` when set.

Run either executable on native Windows or as a guest with the Windows host plugin.
Both return 42 on success. Failure returns the failing HRESULT or an assertion code.
Console checkpoints identify the last successful stage when console output is available.

- `d2d-geometry.exe` creates a Direct2D Factory1 and verifies rectangle area.
- `d2d-device.exe` also uses the WARP and BGRA device options from WinUI initialization. It enables D3D11 multithread protection, passes the DXGI device to Factory1, creates a Direct2D device context, draws into a DXGI surface, and checks BGRA pixels through a D3D11 staging texture.

Both executables passed on native Windows. In Chromium, the geometry probe passed and the device probe returned `0x887a0004` (`DXGI_ERROR_UNSUPPORTED`) from `D3D11CreateDevice`, before Factory1 received a DXGI device.
