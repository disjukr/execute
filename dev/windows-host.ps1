$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)
Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32;
using Microsoft.Win32.SafeHandles;

public static class ExecuteTestPath {
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    private static extern SafeFileHandle CreateFile(string path, uint access, uint share,
      IntPtr security, uint disposition, uint flags, IntPtr template);

    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    private static extern uint GetFinalPathNameByHandle(SafeFileHandle file, StringBuilder path, uint size, uint flags);

    public static string Resolve(string path) {
        using (var handle = CreateFile(path, 0, 7, IntPtr.Zero, 3, 0x02000000, IntPtr.Zero)) {
            if (handle.IsInvalid) throw new Win32Exception(Marshal.GetLastWin32Error());
            var buffer = new StringBuilder(32768);
            uint length = GetFinalPathNameByHandle(handle, buffer, (uint)buffer.Capacity, 0);
            if (length == 0) throw new Win32Exception(Marshal.GetLastWin32Error());
            if (length >= buffer.Capacity) throw new ArgumentException("Resolved path is too long");
            string finalPath = buffer.ToString();
            if (finalPath.Length < 7 || !finalPath.StartsWith(@"\\?\", StringComparison.Ordinal) ||
                finalPath[5] != ':' || finalPath[6] != '\\')
                throw new ArgumentException("Resolved path must be on a drive");
            return finalPath.Substring(4);
        }
    }
}

public static class ExecuteTestPackage {
    [DllImport("kernelbase.dll", CharSet=CharSet.Unicode, ExactSpelling=true)]
    private static extern int CheckIsMSIXPackage(string fullName, out int value);

    public static bool? IsMsix(string fullName) {
        try {
            int value;
            return CheckIsMSIXPackage(fullName, out value) == 0 ? (bool?)(value != 0) : null;
        } catch (EntryPointNotFoundException) { return null; }
    }

    [DllImport("kernelbase.dll", CharSet=CharSet.Unicode, ExactSpelling=true)]
    private static extern int GetPackageStatusForUser(IntPtr token, string fullName, out uint flags);

    public static uint? StatusForCurrentUser(string fullName) {
        try {
            uint flags;
            return GetPackageStatusForUser(IntPtr.Zero, fullName, out flags) == 0 ? (uint?)flags : null;
        } catch (EntryPointNotFoundException) { return null; }
    }

    [DllImport("kernelbase.dll", ExactSpelling=true)]
    private static extern int GetPackageResourcesContext(IntPtr reference, uint index, IntPtr reserved, out IntPtr context);
    [DllImport("kernelbase.dll", ExactSpelling=true)]
    private static extern int GetPackageApplicationResourcesContext(IntPtr reference, uint index, IntPtr reserved, out IntPtr context);
    [DllImport("kernelbase.dll", ExactSpelling=true)]
    private static extern int GetPackageResourcesProperty(IntPtr context, uint key, ref uint size, [Out] byte[] data, out uint kind);

    public static object[] Resources(string fullName, int appIndex) {
        try {
            IntPtr reference;
            if (OpenPackageInfoByFullName(fullName, 0, out reference) != 0) return null;
            try {
                IntPtr context;
                int result = appIndex < 0
                    ? GetPackageResourcesContext(reference, 0, IntPtr.Zero, out context)
                    : GetPackageApplicationResourcesContext(reference, (uint)appIndex, IntPtr.Zero, out context);
                if (result != 0) return null;
                var properties = new object[6];
                for (uint key = 1; key <= properties.Length; key++) {
                    uint size = 0, kind;
                    int status = GetPackageResourcesProperty(context, key, ref size, null, out kind);
                    if ((status != 122 && status != 0) || size > 65535) continue;
                    var data = new byte[size];
                    if (GetPackageResourcesProperty(context, key, ref size, data, out kind) == 0)
                        properties[key - 1] = new { kind, bytes = Convert.ToBase64String(data, 0, (int)size) };
                }
                return properties;
            } finally { ClosePackageInfo(reference); }
        } catch (EntryPointNotFoundException) { return null; }
    }

    [DllImport("kernelbase.dll", CharSet=CharSet.Unicode, ExactSpelling=true)]
    private static extern int GetStagedPackageOrigin(string fullName, out int origin);
    [DllImport("kernelbase.dll", CharSet=CharSet.Unicode, ExactSpelling=true)]
    private static extern int AppXGetOSMaxVersionTested(string fullName, out ulong version);
    [DllImport("kernelbase.dll", CharSet=CharSet.Unicode, ExactSpelling=true)]
    private static extern int OpenPackageInfoByFullName(string fullName, uint flags, out IntPtr reference);
    [DllImport("kernelbase.dll", ExactSpelling=true)]
    private static extern int ClosePackageInfo(IntPtr reference);
    [DllImport("kernelbase.dll", ExactSpelling=true)]
    private static extern int GetPackageGlobalizationContext(IntPtr reference, uint index, IntPtr reserved, out IntPtr context);
    [DllImport("kernelbase.dll", ExactSpelling=true)]
    private static extern int GetPackageGlobalizationProperty(IntPtr context, uint property, ref uint size, out uint value);

    public static uint? GlobalizationFlags(string fullName) {
        try {
            IntPtr reference;
            if (OpenPackageInfoByFullName(fullName, 0, out reference) != 0) return null;
            try {
                IntPtr context;
                if (GetPackageGlobalizationContext(reference, 0, IntPtr.Zero, out context) != 0) return null;
                uint size = sizeof(uint), flags;
                return GetPackageGlobalizationProperty(context, 1, ref size, out flags) == 0 &&
                       size == sizeof(uint) ? (uint?)flags : null;
            } finally {
                ClosePackageInfo(reference);
            }
        } catch (EntryPointNotFoundException) { return null; }
    }

    public static string MaxVersionTested(string fullName) {
        ulong version;
        try {
            return AppXGetOSMaxVersionTested(fullName, out version) == 0 ? version.ToString("X16") : null;
        } catch (EntryPointNotFoundException) { return null; }
    }

    public static int? Origin(string fullName) {
        int origin;
        return GetStagedPackageOrigin(fullName, out origin) == 0 ? (int?)origin : null;
    }
}

public static class ExecuteTestRegistry {
    [DllImport("advapi32.dll", CharSet=CharSet.Unicode)]
    static extern int RegQueryValueEx(SafeRegistryHandle key, string name, IntPtr reserved,
                                      out uint type, byte[] data, ref uint size);

    [DllImport("advapi32.dll", CharSet=CharSet.Unicode)]
    static extern int RegSetValueEx(SafeRegistryHandle key, string name, int reserved,
                                    uint type, byte[] data, int size);

    [DllImport("advapi32.dll", CharSet=CharSet.Unicode)]
    static extern int RegEnumValue(SafeRegistryHandle key, uint index, StringBuilder name,
                                   ref uint nameLength, IntPtr reserved, out uint type,
                                   [Out] byte[] data, ref uint size);

    [DllImport("advapi32.dll", CharSet=CharSet.Unicode)]
    static extern int RegEnumKeyEx(SafeRegistryHandle key, uint index, StringBuilder name,
                                    ref uint nameLength, IntPtr reserved, StringBuilder className,
                                    ref uint classLength, out long lastWrite);

    [DllImport("advapi32.dll", CharSet=CharSet.Unicode)]
    static extern int RegQueryInfoKey(SafeRegistryHandle key, StringBuilder className,
                                     ref uint classLength, IntPtr reserved, out uint subkeys,
                                     out uint maxSubkeyName, out uint maxSubkeyClass,
                                     out uint values, out uint maxValueName, out uint maxValueData,
                                     IntPtr securitySize, out long lastWrite);

    public static object EnumerateValue(string hive, string path, int view, uint index) {
        using (var root = RegistryKey.OpenBaseKey((RegistryHive)Enum.Parse(typeof(RegistryHive), hive),
                                                  view == 32 ? RegistryView.Registry32 : RegistryView.Registry64))
        using (var key = path.Length == 0 ? root : root.OpenSubKey(path, false)) {
            if (key == null) return null;
            var name = new StringBuilder(16384);
            var data = new byte[65536];
            uint nameLength = (uint)name.Capacity, size = (uint)data.Length, type;
            int status = RegEnumValue(key.Handle, index, name, ref nameLength, IntPtr.Zero,
                                      out type, data, ref size);
            if (status == 259) return null;
            if (status != 0) throw new Win32Exception(status);
            return new { name = name.ToString(), type = type, bytes = Convert.ToBase64String(data, 0, (int)size) };
        }
    }

    public static object EnumerateKey(string hive, string path, int view, uint index) {
        using (var root = RegistryKey.OpenBaseKey((RegistryHive)Enum.Parse(typeof(RegistryHive), hive),
                                                  view == 32 ? RegistryView.Registry32 : RegistryView.Registry64))
        using (var key = path.Length == 0 ? root : root.OpenSubKey(path, false)) {
            if (key == null) return null;
            var name = new StringBuilder(16384);
            var className = new StringBuilder(16384);
            uint nameLength = (uint)name.Capacity, classLength = (uint)className.Capacity;
            long lastWrite;
            int status = RegEnumKeyEx(key.Handle, index, name, ref nameLength, IntPtr.Zero,
                                      className, ref classLength, out lastWrite);
            if (status == 259) return null;
            if (status != 0) throw new Win32Exception(status);
            return new { name = name.ToString(), className = className.ToString(),
                lastWriteTime = lastWrite.ToString(System.Globalization.CultureInfo.InvariantCulture) };
        }
    }

    public static object QueryInfo(string hive, string path, int view) {
        using (var root = RegistryKey.OpenBaseKey((RegistryHive)Enum.Parse(typeof(RegistryHive), hive),
                                                  view == 32 ? RegistryView.Registry32 : RegistryView.Registry64))
        using (var key = path.Length == 0 ? root : root.OpenSubKey(path, false)) {
            if (key == null) return null;
            var className = new StringBuilder(16384);
            uint classLength = (uint)className.Capacity;
            uint subkeys, maxSubkeyName, maxSubkeyClass, values, maxValueName, maxValueData;
            long lastWrite;
            int status = RegQueryInfoKey(key.Handle, className, ref classLength, IntPtr.Zero, out subkeys,
                out maxSubkeyName, out maxSubkeyClass, out values, out maxValueName, out maxValueData,
                IntPtr.Zero, out lastWrite);
            if (status != 0) throw new Win32Exception(status);
            return new { className = className.ToString(), subkeyCount = subkeys,
                maxSubkeyNameLength = maxSubkeyName, maxSubkeyClassLength = maxSubkeyClass,
                valueCount = values, maxValueNameLength = maxValueName, maxValueDataLength = maxValueData,
                lastWriteTime = lastWrite.ToString(System.Globalization.CultureInfo.InvariantCulture) };
        }
    }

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

function Find-RegisteredPackageApplication($InstallPath, $Exe) {
    # The manifest is read only from the already verified package, and never
    # evaluate extension executables or dereference an external DTD.
    try {
        $manifest = [ExecuteTestPath]::Resolve([IO.Path]::Combine($InstallPath, 'AppxManifest.xml'))
        if (!$manifest.StartsWith($InstallPath + '\', [StringComparison]::OrdinalIgnoreCase)) { return $null }
        $settings = [System.Xml.XmlReaderSettings]::new()
        $settings.XmlResolver = $null
        $settings.DtdProcessing = [System.Xml.DtdProcessing]::Prohibit
        $reader = [System.Xml.XmlReader]::Create($manifest, $settings)
        try {
            $xml = [System.Xml.XmlDocument]::new()
            $xml.XmlResolver = $null
            $xml.Load($reader)
        } finally { $reader.Dispose() }
        $appIds = [System.Collections.Generic.List[string]]::new()
        $index = -1
        foreach ($app in $xml.SelectNodes("/*[local-name()='Package']/*[local-name()='Applications']/*[local-name()='Application']")) {
            $index++
            $relative = $app.GetAttribute('Executable').Replace('/', '\')
            if (!$relative -or [IO.Path]::IsPathRooted($relative) -or $relative -match '(^|\\)\.\.(\\|$)') { continue }
            try { $target = [ExecuteTestPath]::Resolve([IO.Path]::Combine($InstallPath, $relative)) }
            catch { continue }
            if ($target.StartsWith($InstallPath + '\', [StringComparison]::OrdinalIgnoreCase) -and
                $target.Equals($Exe, [StringComparison]::OrdinalIgnoreCase)) {
                $appIds.Add($app.GetAttribute('Id'))
                $matchedIndex = $index
            }
        }
        if ($appIds.Count -eq 1) { return @{ relativeId = $appIds[0]; appIndex = $matchedIndex } }
        if ($appIds.Count -gt 1) { return @{ relativeId = $null } }
    } catch { }
    return $null
}

function Get-PackageClassSource($Package, $Root, $Rank) {
    $manifest = [IO.Path]::Combine($Root, 'AppxManifest.xml')
    if ([ExecuteTestPath]::Resolve($manifest) -ine $manifest -or
        [IO.FileInfo]::new($manifest).Length -gt 8MB) { throw 'Invalid package manifest path or size' }
    $settings = [Xml.XmlReaderSettings]::new()
    $settings.XmlResolver = $null
    $settings.DtdProcessing = [Xml.DtdProcessing]::Prohibit
    $reader = [Xml.XmlReader]::Create($manifest, $settings)
    try {
        $xml = [Xml.XmlDocument]::new()
        $xml.XmlResolver = $null
        $xml.Load($reader)
    } finally { $reader.Dispose() }
    $ns = [Xml.XmlNamespaceManager]::new($xml.NameTable)
    $ns.AddNamespace('p', 'http://schemas.microsoft.com/appx/manifest/foundation/windows10')
    $paths = [System.Collections.Generic.List[string]]::new()
    $query = "/p:Package/p:Extensions/p:Extension[@Category='windows.activatableClass.inProcessServer']/p:InProcessServer/p:Path"
    foreach ($entry in $xml.SelectNodes($query, $ns)) {
        $relative = $entry.InnerText.Replace('/', '\')
        if ($relative -notmatch '\.dll$' -or $relative -match '[:]|(^|\\)\.\.?(\\|$)' -or [IO.Path]::IsPathRooted($relative)) { continue }
        try {
            $path = [IO.Path]::Combine($Root, $relative)
            if ([ExecuteTestPath]::Resolve($path) -ine $path) { continue }
            $stream = [IO.File]::OpenRead($path)
            $stream.Dispose()
            $paths.Add($path)
        } catch { continue }
    }
    return @{ packageFullName = $Package.Id.FullName; publisher = $Package.Id.Publisher
        packageRoot = $Root; priority = $Rank; manifestText = $xml.OuterXml; readable = $paths.ToArray() }
}

# Resolve only the registered Calculator package. Never invoke the host shell.
function Get-CalculatorExecutable {
    $manager = [Windows.Management.Deployment.PackageManager, Windows.Management.Deployment, ContentType=WindowsRuntime]::new()
    foreach ($package in $manager.FindPackagesForUser('')) {
        if ($package.Id.FamilyName -ne 'Microsoft.WindowsCalculator_8wekyb3d8bbwe' -or $package.IsResourcePackage) { continue }
        $root = $package.InstalledLocation.Path
        $manifest = [xml][IO.File]::ReadAllText([IO.Path]::Combine($root, 'AppxManifest.xml'))
        foreach ($app in $manifest.Package.Applications.Application) {
            if ($app.SelectSingleNode(".//*[local-name()='Protocol' and @Name='ms-calculator']") -and
                $app.Executable -eq 'CalculatorApp.exe') {
                return [IO.Path]::Combine($root, $app.Executable)
            }
        }
    }
    throw 'No installed guest application for ms-calculator:'
}

function Get-PackageLaunchInfo($Exe) {
    $realExe = [ExecuteTestPath]::Resolve($Exe)
    $manager = [Windows.Management.Deployment.PackageManager, Windows.Management.Deployment, ContentType=WindowsRuntime]::new()
    $owner = $null
    $ownerPath = ''
    foreach ($package in $manager.FindPackagesForUser('')) {
        try {
            $installed = $package.InstalledLocation.Path.TrimEnd('\')
            if (!$installed) { continue }
            $dir = [ExecuteTestPath]::Resolve($installed).TrimEnd('\')
        } catch { continue }
        if ($dir.Length -gt $ownerPath.Length -and $realExe.StartsWith($dir + '\', [StringComparison]::OrdinalIgnoreCase)) {
            $owner = $package
            $ownerPath = $dir
        }
    }
    if ($null -eq $owner) { return @{ executablePath = $realExe; paths = @() } }

    $paths = [System.Collections.Generic.List[string]]::new()
    $paths.Add($ownerPath)
    $directories = [System.Collections.Generic.List[object]]::new()
    $head = @{ fullName = $owner.Id.FullName; path = $ownerPath; publisher = $owner.Id.Publisher; flags = 0x10 }
    $origin = [ExecuteTestPackage]::Origin($owner.Id.FullName)
    if ($null -ne $origin) { $head.origin = $origin }
    $version = [ExecuteTestPackage]::MaxVersionTested($owner.Id.FullName)
    if ($version) { $head.maxVersionTested = $version }
      $registrationStatus = [ExecuteTestPackage]::StatusForCurrentUser($owner.Id.FullName)
      if ($null -ne $registrationStatus) { $head.registrationStatus = $registrationStatus }
    $isMsix = [ExecuteTestPackage]::IsMsix($owner.Id.FullName)
    if ($null -ne $isMsix) { $head.isMsix = $isMsix }
    $directories.Add($head)
    $graph = [System.Collections.Generic.List[object]]::new()
    $graph.Add($owner)
    # Dependencies are the resolved registrations, not a recursive disk scan.
    $pending = [System.Collections.Generic.Queue[object]]::new()
    $seen = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $direct = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    [void] $seen.Add($owner.Id.FullName)
    foreach ($dep in $owner.Dependencies) {
        [void] $direct.Add($dep.Id.FullName)
        $pending.Enqueue($dep)
    }
    while ($pending.Count) {
        $dep = $pending.Dequeue()
        if (-not $seen.Add($dep.Id.FullName)) { continue }
        $dir = $dep.InstalledLocation.Path
        if ($dir) {
            $paths.Add($dir)
            try {
                $resolved = [ExecuteTestPath]::Resolve($dir).TrimEnd('\')
                if ($resolved) {
                    $flags = 0
                    if ($dep.IsFramework) { $flags = $flags -bor 0x1 }
                    if ($dep.IsResourcePackage) { $flags = $flags -bor 0x2 }
                    elseif ($dep.IsBundle) { $flags = $flags -bor 0x4 }
                    elseif ($direct.Contains($dep.Id.FullName)) { $flags = $flags -bor 0x20 }
                    if ($dep.IsOptional) { $flags = $flags -bor 0x8 }
                    if ($dep.IsDevelopmentMode) { $flags = $flags -bor 0x10000 }
                    $entry = @{ fullName = $dep.Id.FullName; path = $resolved
                        publisher = $dep.Id.Publisher; flags = $flags }
                    $origin = [ExecuteTestPackage]::Origin($dep.Id.FullName)
                    if ($null -ne $origin) { $entry.origin = $origin }
                    $version = [ExecuteTestPackage]::MaxVersionTested($dep.Id.FullName)
                    if ($version) { $entry.maxVersionTested = $version }
                    $registrationStatus = [ExecuteTestPackage]::StatusForCurrentUser($dep.Id.FullName)
                    if ($null -ne $registrationStatus) { $entry.registrationStatus = $registrationStatus }
                    $isMsix = [ExecuteTestPackage]::IsMsix($dep.Id.FullName)
                    if ($null -ne $isMsix) { $entry.isMsix = $isMsix }
                    $directories.Add($entry)
                    $graph.Add($dep)
                }
            } catch { }
        }
        foreach ($child in $dep.Dependencies) { $pending.Enqueue($child) }
    }

    $result = @{ executablePath = $realExe; paths = $paths.ToArray() }
    $registered = Find-RegisteredPackageApplication $ownerPath $realExe
    if ($null -ne $registered) {
        if ($registered.relativeId) {
            try {
                $result.classSources = @(for ($i = 0; $i -lt $graph.Count; $i++) {
                    if (!$graph[$i].IsResourcePackage) {
                        Get-PackageClassSource $graph[$i] $directories[$i].path $i
                    }
                })
            } catch { Write-Verbose "No WinRT class catalog: $_" }
        }
        $data = @{ packageFullName = $owner.Id.FullName; packageFamilyName = $owner.Id.FamilyName
            packagePublisher = $owner.Id.Publisher; executablePath = $realExe; packageDirectories = $directories.ToArray() }
        $globalization = [ExecuteTestPackage]::GlobalizationFlags($owner.Id.FullName)
        if ($null -ne $globalization) { $data.globalizationFlags = $globalization }
        if ($registered.relativeId -cmatch '^[a-zA-Z0-9.]{1,64}$') {
            $data.applicationUserModelId = $owner.Id.FamilyName + '!' + $registered.relativeId
            $data.applicationResources = [ExecuteTestPackage]::Resources($owner.Id.FullName, $registered.appIndex)
        }
        $data.packageResources = [ExecuteTestPackage]::Resources($owner.Id.FullName, -1)
        try {
            $appData = [Windows.Management.Core.ApplicationDataManager, Windows.Management.Core, ContentType=WindowsRuntime]::CreateForPackageFamily($owner.Id.FamilyName)
            try { if ($appData.LocalFolder.Path) { $data.localFolder = $appData.LocalFolder.Path } } catch { }
            try { if ($appData.TemporaryFolder.Path) { $data.temporaryFolder = $appData.TemporaryFolder.Path } } catch { }
            try { if ($appData.RoamingFolder.Path) { $data.roamingFolder = $appData.RoamingFolder.Path } } catch { }
        } catch { } # No generic AppData fallback if Windows cannot expose this store.
        $result.packageData = $data
        # A classic UWP process uses the App SDK's in-process dispatcher in
        # Execute. Keep this single runtime asset outside the package graph.
        if ($owner.Id.FamilyName -in @('Microsoft.WindowsCalculator_8wekyb3d8bbwe',
            'Microsoft.WindowsTerminal_8wekyb3d8bbwe', 'Microsoft.WindowsTerminalPreview_8wekyb3d8bbwe')) {
            # Older side-by-side runtimes lack the composition session interface.
            $runtimes = $manager.FindPackagesForUser('') | Where-Object {
                $_.Id.FamilyName -eq 'Microsoft.WindowsAppRuntime.2_8wekyb3d8bbwe' -and
                    $_.Id.Architecture.ToString() -eq 'X64'
            } | Sort-Object -Descending -Property {
                # Prefer a standalone dispatcher over one requiring FrameworkUdk.
                $_.Id.Version.Minor -lt 6
            }, {
                $v = $_.Id.Version
                [version]::new($v.Major,$v.Minor,$v.Build,$v.Revision)
            }
            foreach ($runtime in $runtimes) {
                $dispatcher = [IO.Path]::Combine($runtime.InstalledLocation.Path,'CoreMessagingXP.dll')
                if ([IO.File]::Exists($dispatcher)) {
                    $result.dispatcher = [ExecuteTestPath]::Resolve($dispatcher)
                    break
                }
            }
        }
    }
    return $result
}

while ($null -ne ($line = [Console]::ReadLine())) {
    $message = $null
    try {
        $message = ConvertFrom-Json -InputObject $line
        $result = switch ($message.operation) {
            'registry' { [ExecuteTestRegistry]::Query($message.hive, $message.path, $message.view, $message.name, $message.read) }
            'registryEnumValue' { [ExecuteTestRegistry]::EnumerateValue($message.hive, $message.path, $message.view, $message.index) }
            'registryEnumKey' { [ExecuteTestRegistry]::EnumerateKey($message.hive, $message.path, $message.view, $message.index) }
            'registryQueryInfo' { [ExecuteTestRegistry]::QueryInfo($message.hive, $message.path, $message.view) }
            'registryWrite' { [ExecuteTestRegistry]::Write($message.hive, $message.path, $message.view, $message.name, $message.type, $message.bytes) }
            'calculator' { Get-CalculatorExecutable }
            'packages' { Get-PackageLaunchInfo $message.exe }
            'temporaryAttribute' {
                ([IO.File]::GetAttributes([string]$message.path) -band [IO.FileAttributes]::Temporary) -ne 0
            }
            'securityZone' {
                $fileUri = [Uri]::new([string]$message.path)
                [int][System.Security.Policy.Zone]::CreateFromUrl($fileUri.AbsoluteUri).SecurityZone
            }
            'driveType' { [IO.DriveInfo]::new([string]$message.path).DriveType.ToString() }
            default { throw 'Unknown Windows helper operation' }
        }
        $reply = @{ id = $message.id; value = $result }
    } catch {
        $reply = @{ id = $message.id; error = $_.Exception.Message }
    }
    [Console]::WriteLine((ConvertTo-Json -InputObject $reply -Depth 5 -Compress))
}
