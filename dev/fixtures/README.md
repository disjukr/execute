# Windows host graphics and windowing probes

These opt-in probes exercise the native Windows DLLs inside Execute using the
Windows host file provider and Chromium. Each probe exits with code 42 on success.

- `windows-wic-png` calls `WICCreateImagingFactory_Proxy`, the entry point DWM
  imports. It decodes an in-memory PNG and checks the frame count, size, and
  exact BGRA pixels, including translucent alpha.
- `windows-d3dcompiler` loads `d3dcompiler_47.dll` and checks that valid HLSL
  produces DXBC and malformed HLSL returns an error with a diagnostic blob.
- `windows-warp-adapter` opens the system WARP driver through DXGI and verifies
  a software adapter remains usable after releasing the factory and library reference.
- `windows-warp-memory-dc` checks that the guest GDI32 paints directly into
  caller-owned 32-bit pixels, preserves row padding, and releases only the
  DC and bitmap handles.
- `windows-warp-trim` verifies distinct native DXCore trim registrations,
  removal by handle and callback, and re-registration on the guest
  render-only adapter.
- `windows-xaml-d3d11` opens the System32 DXGI factory, selects the WARP
  adapter by its enumerated identity, and requests a BGRA device with
  WinUI's seven feature levels. Success requires a device, its immediate
  context, a negotiated feature level from the requested list, and a
  device-removal event that stays unsignaled while the device is healthy.
  `windows-xaml-d3d11-readback` also clears a render target and checks every
  BGRA pixel through a CPU-readable staging texture.
  `windows-dcomp-factory` attaches a 321×225 WARP surface to a window,
  rejects a partial first draw, then commits a full draw and a dirty rectangle.
- `windows-xaml-d2d-text` draws `A` with System32 Direct2D and bundled DirectWrite on
  the WARP device. It requires a successful `EndDraw` and reads back the
  glyph and unchanged background pixels from the BGRA target.
- `windows-dxcore-warp` loads the native System32 WARP and DXCore DLLs, opens
  the guest WARP adapter by LUID, and checks its reported identity and software
  classification after releasing the factory.
- `windows-d2d-wic` uses the native Direct2D factory to draw two colors into a
  native WIC bitmap and checks exact BGRA pixels. It also exercises the
  WIC render target's D3D11 WARP device creation. `windows-d2d-wic-system`
  runs the same pixel checks after explicitly loading System32 WARP and DXGI.
- `windows-reparent-window` converts a hidden top-level window into a child
  and checks both style callbacks, the window's screen rectangle, visibility,
  zero-size placement at the bottom of its sibling stack, and destruction with
  its new parent. With command line `1`, successive Space presses in the
  parent attach, hide, restore, and destroy the child.
- `windows-rich-edit-kernel` checks the Kernel32 exports used by packaged
  RichEdit and WinUIEdit, including local atoms, movable global memory,
  locale-aware comparison, package identity, and a guest threadpool callback.

Build the probes from the repository root with Zig and the Windows SDK. Set
`$sdkLib` to the SDK's `um\x64` directory if it is installed elsewhere.

```powershell
$sdkLib = "C:\Program Files (x86)\Windows Kits\10\Lib\10.0.26100.0\um\x64"
New-Item -ItemType Directory -Force build/windows-host-probes | Out-Null
foreach ($name in 'windows-wic-png', 'windows-d3dcompiler', 'windows-warp-adapter', 'windows-warp-memory-dc', 'windows-warp-trim', 'windows-xaml-d3d11', 'windows-xaml-d3d11-readback', 'windows-dcomp-factory', 'windows-xaml-d2d-text', 'windows-dxcore-warp', 'windows-d2d-wic', 'windows-d2d-wic-system', 'windows-reparent-window', 'windows-rich-edit-kernel') {
    $out = "build/windows-host-probes/$name"
    $source = $name
    $defines = @()
    $imports = @("$sdkLib/kernel32.lib")
    if ($name -eq 'windows-reparent-window') {
        $imports += @("$sdkLib/user32.lib", "$sdkLib/gdi32.lib")
    }
    if ($name -eq 'windows-d2d-wic-system') {
        $source = 'windows-d2d-wic'
        $defines = @('-DEXECUTE_PROBE_SYSTEM_DXGI')
    }
    if ($name -eq 'windows-xaml-d3d11-readback') {
        $source = 'windows-xaml-d3d11'
        $defines = @('-DPROBE_READBACK')
    }
    if ($name -eq 'windows-dcomp-factory') {
        $source = 'windows-xaml-d3d11'
        $defines = @('-DPROBE_DCOMP_FACTORY')
        zig c++ -target x86_64-windows-gnu -O2 -ffreestanding -fno-exceptions -fno-rtti -c dev/fixtures/windows-dcomp-factory.cpp -o "$out.cpp.obj"
        if ($LASTEXITCODE -ne 0) { throw "Couldn't compile $name" }
        $imports += @("$out.cpp.obj", "$sdkLib/user32.lib", "$sdkLib/dcomp.lib")
    }
    if ($name -eq 'windows-xaml-d2d-text') {
        $source = 'windows-xaml-d3d11'
        $defines = @('-DPROBE_D2D_TEXT')
    }
    zig cc -target x86_64-windows-gnu -O2 -ffreestanding -idirafter vendor/wine/include @defines -c "dev/fixtures/$source.c" -o "$out.obj"
    if ($LASTEXITCODE -ne 0) { throw "Couldn't compile $name" }
    zig lld-link /machine:x64 /subsystem:console /nodefaultlib /entry:start "/out:$out.exe" "$out.obj" @imports
    if ($LASTEXITCODE -ne 0) { throw "Couldn't link $name" }
}
```

With the Windows host test prerequisites and built runtime described in
[the development README](../README.md), set `EXECUTE_TEST_CHROME` and run each
probe in the browser.

```powershell
node dev/windows-host-exit.test.mjs --guest-probe build/windows-host-probes/windows-wic-png.exe 42
node dev/windows-host-exit.test.mjs --guest-probe build/windows-host-probes/windows-d3dcompiler.exe 42
node dev/windows-host-exit.test.mjs --guest-probe build/windows-host-probes/windows-warp-adapter.exe 42
node dev/windows-host-exit.test.mjs --guest-probe build/windows-host-probes/windows-warp-memory-dc.exe 42
node dev/windows-host-exit.test.mjs --guest-probe build/windows-host-probes/windows-warp-trim.exe 42
node dev/windows-host-exit.test.mjs --guest-probe build/windows-host-probes/windows-xaml-d3d11.exe 42
node dev/windows-host-exit.test.mjs --guest-probe build/windows-host-probes/windows-xaml-d3d11-readback.exe 42
node dev/windows-host-exit.test.mjs --guest-probe build/windows-host-probes/windows-dcomp-factory.exe 42
$env:EXECUTE_TEST_GUEST_TIMEOUT_MS = '180000' # Cold DirectWrite font discovery can exceed 40 seconds.
node dev/windows-host-exit.test.mjs --guest-probe build/windows-host-probes/windows-xaml-d2d-text.exe 42
Remove-Item Env:EXECUTE_TEST_GUEST_TIMEOUT_MS
node dev/windows-host-exit.test.mjs --guest-probe build/windows-host-probes/windows-dxcore-warp.exe 42
node dev/windows-host-exit.test.mjs --guest-probe build/windows-host-probes/windows-d2d-wic.exe 42
node dev/windows-host-exit.test.mjs --guest-probe build/windows-host-probes/windows-d2d-wic-system.exe 42
node dev/windows-host-exit.test.mjs --guest-probe build/windows-host-probes/windows-reparent-window.exe 42
node dev/windows-host-exit.test.mjs --guest-probe build/windows-host-probes/windows-rich-edit-kernel.exe 42
```

The packaged Notepad test allows 180 seconds per wait. Classic Notepad and
ordinary guest probes allow 40 seconds. `EXECUTE_TEST_GUEST_TIMEOUT_MS` accepts
an override from 1 to 600000 milliseconds.

Set `EXECUTE_TEST_WIN32_DEBUG=1` to include guest debug strings in local test logs.
For packaged Notepad, `EXECUTE_TEST_NOTEPAD_SCREENSHOTS` selects a directory for
startup and input screenshots. The editor must paint details and visibly add
and remove the test text before the check passes. To test the installed AMD64
package with WARP reads disabled, run the following in PowerShell.

```powershell
$dir = (Get-AppxPackage Microsoft.WindowsNotepad).InstallLocation
$env:EXECUTE_TEST_WEBGPU = "1"
$env:EXECUTE_TEST_NOTEPAD_SCREENSHOTS = "$PWD/build/notepad-screenshots"
node dev/windows-host-exit.test.mjs --notepad (Join-Path $dir "Notepad/Notepad.exe")
```

## WinUI startup regressions

Run the following probes from the repository root with the same Chromium
and runtime settings. They cover the NTDLL strings used by WinUI, message
delivery from worker threads, default timer queue callbacks and deletion,
DPI and monitor queries, named event queries, per-thread keyboard layout
changes, hidden child window placement, and DirectComposition target and
visual lifetimes. A probe failure stops the loop. To verify the editor itself,
use the separate `--notepad` test with the path to the installed package executable.

```powershell
$sdkLib = "C:\Program Files (x86)\Windows Kits\10\Lib\10.0.26100.0\um\x64"
New-Item -ItemType Directory -Force build/windows-host-probes | Out-Null
foreach ($probe in 'windows-ntdll-strings.c', 'windows-post-message-only.c',
         'windows-object-name.c', 'windows-string-length.c', 'windows-invariant-sort.c',
         'windows-send-notify-message.c', 'windows-timer-queue.c', 'windows-display-monitor.c',
         'windows-keyboard-layout.c', 'windows-context-callback.c',
         'windows-section-handoff.c', 'windows-editor-position.c',
         'windows-child-style.c', 'windows-hidden-child.cpp', 'windows-dcomp-visual-relative-size.cpp',
         'windows-composition-input.c', 'windows-composition-channel.c', 'windows-composition-scene.c', 'windows-titlebar-weak.c',
         'windows-input-site.c') {
    $out = "build/windows-host-probes/" + [IO.Path]::GetFileNameWithoutExtension($probe)
    zig cc -target x86_64-windows-gnu -O2 -ffreestanding -fno-stack-protector -c "dev/fixtures/$probe" -o "$out.obj"
    if ($LASTEXITCODE) { throw "Couldn't compile $probe" }
    zig lld-link /machine:x64 /subsystem:console /nodefaultlib /entry:start "/out:$out.exe" "$out.obj" "$sdkLib/kernel32.lib" "$sdkLib/user32.lib" "$sdkLib/gdi32.lib" "$sdkLib/ole32.lib"
    if ($LASTEXITCODE) { throw "Couldn't link $probe" }
    $checks = @()
    if ($probe -eq "windows-composition-scene.c") { $checks += "--check-composition-scene" }
    node dev/windows-host-exit.test.mjs --guest-probe "$out.exe" 42 @checks
    if ($LASTEXITCODE) { throw "Failed $probe" }
}
```

## Browser D3D11 preview on Windows

The browser Direct3D implementation is a separate AMD64 DLL set under `assets/d3d11/`.
AMD64 guests select it automatically when WebGPU is available, alongside the bundled
DirectComposition and DirectWrite implementations. Set `d3d11Preview: true` to require
WebGPU for a launch or `false` to disable it.
Run `node dev/windows-host-exit.test.mjs --calculator-ui` with
`EXECUTE_TEST_WEBGPU=1` to deny guest d3d10warp.dll reads and verify rendering.
Use `EXECUTE_TEST_WEBGPU=loss` to destroy the compositor device after the menu opens
and check that Canvas can present subsequent Calculator frames. The preview currently exercises a subset of
the base device/context SDK ABI. Its 10.0 selection is a test profile only.
Unimplemented HRESULT slots can return E_NOTIMPL and unsupported void methods
of the experimental D3D device can terminate the guest. Use controlled probes.

Build with `node lib/build.js build/preview`. Serve
`build/preview/assets` as the Windows host's `execute-runtime` directory.
Use the Chrome and public directory settings in the Windows host test guide.
The text probe also needs installed fonts and the guest font registry.

```powershell
$SdkLib = "C:\Program Files (x86)\Windows Kits\10\Lib\10.0.26100.0\um\x64"
./dev/fixtures/check-browser-d3d11.ps1 -SdkLib $SdkLib -Cases clear,composition,text
```

The draw probe additionally requires the local-only Iridia compiler. Follow
[the pinned compiler setup](../../lib/tests/fixtures/iridia-webgpu/README.md)
with Rust 1.99.0, the wasm32-unknown-unknown target and the pinned source.
On Windows use the normalized local build below. The output file must be new.

```powershell
$env:CARGO = "$HOME/.cargo/bin/cargo.exe"
$compiler = Join-Path $env:TEMP ("iridia-" + [guid]::NewGuid() + ".wasm")
node lib/tests/fixtures/iridia-webgpu/build.mjs build/iridia-src $compiler --local-stages
if ($LASTEXITCODE) { throw "Failed to build compiler" }
Copy-Item $compiler "$env:EXECUTE_TEST_PUBLIC_DIR/execute-runtime/d3d11/iridia.wasm"
./dev/fixtures/check-browser-d3d11.ps1 -SdkLib $SdkLib -Cases draw
```

The worker checks the artifact digest before instantiation. The compiler is
excluded from normal builds and releases. Preserve the licensing and source
requirements in the compiler setup guide if preparing any distribution.

- **clear** creates a device via D3D11CreateDevice and verifies all 21 BGRA
  pixels through CopyResource and a staging Map.
- **draw** uses pinned Wine DXBC for a float4 POSITION and a constant pixel
  color. It checks validation-only shader creation, Draw and the four pixels
  of a small target.
- **composition** freezes a magenta render target at EndDraw, overwrites the
  source with green, and checks the committed texture and its translated bounds.
- **text** uses D2D1CreateDeviceContext on a DXGI surface, the Wine DrawText
  layout path, Wine DirectWrite glyph analysis, and a grayscale GPU mask.
  It checks text coverage, background, a rectangle, nearest-neighbor bitmap
  scaling and WebGPU submissions.
