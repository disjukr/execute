param(
    [Parameter(Mandatory = $true)][string]$Output,
    [string]$Zig = "zig"
)

$ErrorActionPreference = "Stop"
New-Item -Path $Output -ItemType Directory -Force | Out-Null
$Out = (Resolve-Path -LiteralPath $Output).Path
$Control = Join-Path $Out "execute-native-exit-control.exe"
$Dll = Join-Path $Out "execute-native-exit-probe.dll"
$Flags = @("-target", "x86_64-windows-gnu", "-O2", "-Wall", "-Wextra", "-Werror")
& $Zig cc @Flags -shared (Join-Path $PSScriptRoot "probe.c") -o $Dll
if ($LASTEXITCODE -ne 0) { throw "Could not build the native probe DLL" }
& $Zig cc @Flags (Join-Path $PSScriptRoot "control.c") -o $Control
if ($LASTEXITCODE -ne 0) { throw "Could not build the native control program" }

foreach ($Mode in @("retained", "final")) {
    $Stdout = Join-Path $Out "$Mode.out"
    $Stderr = Join-Path $Out "$Mode.err"
    $Process = Start-Process -FilePath $Control -ArgumentList $Mode -WorkingDirectory $Out -WindowStyle Hidden -PassThru -RedirectStandardOutput $Stdout -RedirectStandardError $Stderr
    try {
        if (!$Process.WaitForExit(15000)) {
            $Process.Kill()
            $Process.WaitForExit()
            throw "Native control timed out for mode $Mode"
        }
        Get-Content -LiteralPath $Stdout
        if ($Process.ExitCode -ne 0) {
            Get-Content -LiteralPath $Stderr
            throw "Native control failed for mode $Mode"
        }
    } finally {
        $Process.Dispose()
    }
}
