# SPDX-License-Identifier: MIT
# Run from the repository root after building the runtime.
param(
    [Parameter(Mandatory)][string]$SdkLib,
    [ValidateSet('clear','draw','composition','text')][string[]]$Cases = @('clear','draw','composition','text')
)
$ErrorActionPreference = 'Stop'
$dir = "build/windows-host-probes"
New-Item -ItemType Directory -Force $dir | Out-Null
$previous = $env:EXECUTE_TEST_D3D11_PREVIEW
try {
    foreach ($case in $Cases) {
        $env:EXECUTE_TEST_D3D11_PREVIEW = $case
        $out = "$dir/browser-d3d11-$case"
        $libs = @("$SdkLib/kernel32.lib", "$SdkLib/d3d11.lib")
        if ($case -eq 'composition') {
            $libs += @("$SdkLib/user32.lib", "$SdkLib/dcomp.lib")
            zig c++ -target x86_64-windows-gnu -O2 -ffreestanding -fno-exceptions -fno-rtti -fno-stack-protector -c dev/fixtures/browser-d3d11-dcomp.cpp -o "$out.obj"
        } else {
            $defines = @('-DPROBE_BROWSER','-DPROBE_READBACK')
            if ($case -eq 'text') {
                $defines += '-DPROBE_D2D_TEXT'
                $libs += @("$SdkLib/gdi32.lib", "$SdkLib/runtimeobject.lib")
            }
            if ($case -eq 'draw') {
                node dev/fixtures/browser-d3d11-shaders.mjs "$dir/shader-fixture-code.h"
                if ($LASTEXITCODE) { throw 'Could not extract pinned Wine shaders' }
                $defines += @('-DPROBE_DRAW',"-I$dir")
            }
            zig cc -target x86_64-windows-gnu -O2 -ffreestanding -fno-stack-protector @defines -c dev/fixtures/windows-xaml-d3d11.c -o "$out.obj"
        }
        if ($LASTEXITCODE) { throw "Could not compile $case" }
        zig lld-link /machine:x64 /subsystem:console /entry:start /nodefaultlib "/out:$out.exe" "$out.obj" @libs
        if ($LASTEXITCODE) { throw "Could not link $case" }
        node dev/windows-host-exit.test.mjs --guest-probe "$out.exe" 42
        if ($LASTEXITCODE) { throw "Browser D3D11 probe failed for $case" }
    }
} finally {
    $env:EXECUTE_TEST_D3D11_PREVIEW = $previous
}
