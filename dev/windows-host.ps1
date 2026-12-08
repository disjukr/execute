$ErrorActionPreference = 'Stop'
[Console]::InputEncoding = [System.Text.UTF8Encoding]::new($false)
[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)
Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
using Microsoft.Win32;
using Microsoft.Win32.SafeHandles;

public static class ExecuteTestRegistry {
    [DllImport("advapi32.dll", CharSet=CharSet.Unicode)]
    static extern int RegQueryValueEx(SafeRegistryHandle key, string name, IntPtr reserved,
                                      out uint type, byte[] data, ref uint size);

    [DllImport("advapi32.dll", CharSet=CharSet.Unicode)]
    static extern int RegSetValueEx(SafeRegistryHandle key, string name, int reserved,
                                    uint type, byte[] data, int size);

    public static void Write(string hive, string path, int view, string name, uint type, string encoded) {
        byte[] data = Convert.FromBase64String(encoded);
        using (var root = RegistryKey.OpenBaseKey((RegistryHive)Enum.Parse(typeof(RegistryHive), hive),
                                                  view == 32 ? RegistryView.Registry32 : RegistryView.Registry64))
        using (var key = root.OpenSubKey(path, true)) {
            if (key == null) throw new Win32Exception(2);
            int status = RegSetValueEx(key.Handle, name, 0, type, data, data.Length);
            if (status != 0) throw new Win32Exception(status);
        }
    }

    public static object Query(string hive, string path, int view, string name, bool read) {
        using (var root = RegistryKey.OpenBaseKey((RegistryHive)Enum.Parse(typeof(RegistryHive), hive),
                                                  view == 32 ? RegistryView.Registry32 : RegistryView.Registry64))
        using (var key = path.Length == 0 ? root : root.OpenSubKey(path, false)) {
            if (!read) return key != null;
            if (key == null) return null;
            for (int attempt = 0; attempt < 3; ++attempt) {
                uint size = 0, type;
                int status = RegQueryValueEx(key.Handle, name, IntPtr.Zero, out type, null, ref size);
                if (status == 2) return null;
                if (status != 0) throw new Win32Exception(status);
                // Same maximum as the guest registry transport.
                if (size > 65536) throw new InvalidOperationException("Registry value is too large");
                var data = new byte[size];
                status = RegQueryValueEx(key.Handle, name, IntPtr.Zero, out type, data, ref size);
                if (status == 2) return null;
                if (status == 234 || size > data.Length) continue;
                if (status != 0) throw new Win32Exception(status);
                return new { type = type, bytes = Convert.ToBase64String(data, 0, (int)size) };
            }
            throw new InvalidOperationException("Registry value changed during read");
        }
    }
}
'@

function Get-PackageDirectories($Exe) {
    $manager = [Windows.Management.Deployment.PackageManager, Windows.Management.Deployment, ContentType=WindowsRuntime]::new()
    $owner = $null
    $ownerPath = ''
    foreach ($package in $manager.FindPackagesForUser('')) {
        try { $dir = $package.InstalledLocation.Path.TrimEnd('\') } catch { continue }
        if ($dir.Length -gt $ownerPath.Length -and $Exe.StartsWith($dir + '\', [StringComparison]::OrdinalIgnoreCase)) {
            $owner = $package
            $ownerPath = $dir
        }
    }
    if ($null -eq $owner) { return }
    $ownerPath
    # Dependencies are the resolved registrations, not a recursive disk scan.
    $pending = [System.Collections.Generic.Queue[object]]::new()
    $seen = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    [void] $seen.Add($owner.Id.FullName)
    foreach ($dep in $owner.Dependencies) { $pending.Enqueue($dep) }
    while ($pending.Count) {
        $dep = $pending.Dequeue()
        if (-not $seen.Add($dep.Id.FullName)) { continue }
        $dir = $dep.InstalledLocation.Path
        if ($dir) { $dir }
        foreach ($child in $dep.Dependencies) { $pending.Enqueue($child) }
    }
}

while ($null -ne ($line = [Console]::ReadLine())) {
    $message = $null
    try {
        $message = ConvertFrom-Json -InputObject $line
        $result = switch ($message.operation) {
            'registry' { [ExecuteTestRegistry]::Query($message.hive, $message.path, $message.view, $message.name, $message.read) }
            'registryWrite' { [ExecuteTestRegistry]::Write($message.hive, $message.path, $message.view, $message.name, $message.type, $message.bytes) }
            'packages' { @{ paths = @(Get-PackageDirectories $message.exe) } }
            default { throw 'Unknown Windows helper operation' }
        }
        $reply = @{ id = $message.id; value = $result }
    } catch {
        $reply = @{ id = $message.id; error = $_.Exception.Message }
    }
    [Console]::WriteLine((ConvertTo-Json -InputObject $reply -Depth 5 -Compress))
}
