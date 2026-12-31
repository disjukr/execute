# @disjukr/execute

A Solid 2 desktop for running Windows executables in the browser.

**Why are there DLLs in this package?** A Windows program imports functions
by library name and sometimes by ordinal. For example, a call to
`user32.dll!CreateWindowExW` needs the Windows calling convention, pointers
and structures. Execute builds Windows PE images that supply those entry
points. Its loader maps the images into **guest memory** in a browser worker.
The CPU emulator runs the guest instructions. Execute translates supported
window operations into browser UI. See the [file inventory and sources](#runtime-files)
and [verification instructions](#verify-a-release).

There are no `preinstall`, `install` or `postinstall` hooks. The optional
[asset copier](https://github.com/disjukr/execute/blob/main/lib/bin/copy-assets.js)
is a Node command you run explicitly. It copies static files and license
notices to the directory you specify. It never runs an EXE, registers a DLL
or installs a driver on your computer.

**Only run programs you trust.** Start with `memoryFileSystem`. File, registry
and other providers expose the capabilities the embedding page grants.
A provider connected to a real machine can expose private data and allow a
guest to change files or settings. The emulator is not a security boundary
for untrusted code.

## Quick start

Run `pnpm dev` from `lib/` in the source repository to open the file-picker demo.

```sh
pnpm add @disjukr/execute solid-js@2 @solidjs/web@2
pnpm exec execute-runtime-assets public/execute-runtime
```

```tsx
import { ExecuteDesktop, memoryFileSystem } from "@disjukr/execute";
import "@disjukr/execute/style.css";

export function App(props: { exe: File; data: File }) {
  const path = "C:\\Apps\\Example\\app.exe";
  const fs = memoryFileSystem({
    [path]: props.exe,
    "C:\\Apps\\Example\\data.bin": props.data,
  });
  return <div style={{ height: "100dvh" }}>
    <ExecuteDesktop fileSystem={fs} shortcuts={[{ path, label: "Example" }]} />
  </div>;
}
```

Use the reactive `muted` prop to control sound. The `locale` prop selects the ANSI and OEM code pages and default resource language for new launches (`ja_JP`, `ko_KR`, `zh_CN`, or `zh_TW`). When the prop is omitted, Execute reads the ANSI code page, system locale, regional format and installed UI language from the connected Windows registry. Without those settings, the default code page is Japanese (932) and the default locale is en-US.

Supply a reactive shortcut list to update the desktop. Implement `onShortcutRename(path, label)` and `onShortcutRemove(path)` to enable those actions. Removing a shortcut leaves its file and any running process intact.

[Pulmu](https://github.com/disjukr/execute/tree/main/pulmu) executes both
i386 and AMD64 code. The generated Wasm interpreter starts running while
background workers compile frequently visited blocks. A process can also
use precompiled DLL pages when their complete instruction bytes match.
All four tiers share the same guest registers and Memory64 mappings.

By default, Tier 2 selects a specialization for each hot path
(`tier2="auto"`). It keeps the baseline when the predicted benefit
does not cover the cost. Pass `tier2={true}` to use page promotion,
`tier2="paths"` to use observed paths without automatic pass selection,
or `tier2="loop"` for sampled PE32 call loops only. Pass
`tier2={false}` to disable promotion. All settings keep baseline
compilation and bundled DLL packs active. Pass `onPulmu` separately
to collect compiler jobs, pack reads and per-thread instruction counters.

The optional `execute-pulmu-pages` IndexedDB database stores profiles
and compiled modules on the current origin. Profiles identify frequently
visited offsets. A module record can include program bytes and constants.
Use a trusted origin. The runtime checks the build and the complete code
window before reuse. Clearing this database removes both stores.

An executable launch can specify arguments and a working directory:

```tsx
const launch = {
  path: "C:\\Apps\\Example\\app.exe",
  args: ["--read-only", "D:\\My Documents\\notes.txt"],
  cwd: "D:\\My Documents",
};

<ExecuteDesktop fileSystem={fs} shortcuts={[]} autoRun={launch} />
```

The first defined `autoRun` value launches once per mounted desktop, even with no shortcuts. If the executable is not ready, leave `autoRun` undefined until it is available in the file system. A string is shorthand for `{ path }`; it does not look up a shortcut or use its options. Set the same launch fields on a shortcut to use them when opening its icon manually.

Pass arguments separately, without the executable name or shell quoting. Execute builds the guest Windows command line and rejects embedded NULs and command lines longer than 2,047 UTF-16 code units. Both `path` and `cwd` refer to the guest file system, not the browser host.

A custom file system implements `readFile(path)` and returns a `Blob`, `Uint8Array`, or `undefined` for a missing file. Implement `writeFile(path, contents)` to allow creation and modification. It receives the complete replacement contents as a `Uint8Array`. Both methods can be asynchronous. Resolve a write once later reads will see the new contents, or reject it to report failure to the EXE.

Remote adapters can optionally provide `probeRead(path)` and `readRange(path, offset, count)`.
The probe verifies read access and returns the current file size. With both methods available,
opening a large file for reading no longer downloads it just to inspect the header.
While a read-only handle excludes writes and replacement, Execute can reuse
a window for short reads. After at least two consecutive reads totaling 512 KiB,
Execute may read an unlocked synchronous handle in blocks of up to 2 MiB.
One stream per launch can fetch the next block while the application consumes
the current one. A failed or short prefetch falls back to the requested range. Handles that permit writers or replacement
read live ranges. A synchronous reader can still seek locally using a shared
file position that the host can reclaim.
A range read returns a fresh transferable `ArrayBuffer` of at most `count` bytes, shortened at EOF.
Both return `undefined` for a missing file and reject access failures. The adapter must apply the same path and access rules as `readFile`.

AMD64 writable file mappings use the adapter's `readFile` and `writeFile`.
They can extend a file with zeroes. Views of the same section share memory
within a process. `FlushViewOfFile` writes back the changed range and
unmapping a view also requests writeback. These operations leave the file
cursor alone. A writable mapping retains its file share reservation after
the source handle closes. Separate file mappings do not provide live cache
coherence or cross-process writeback. Call `FlushViewOfFile` to check the
adapter's result before unmapping.

### Explorer and file dialogs

`ExecuteDesktop` provides Explorer and file dialogs when the file system
implements `listDirectory` and `stat`. Use the taskbar folder or
Ctrl+Shift+E to browse. The views use the guest file system, including
its change notifications and write permissions.

```tsx
<ExecuteDesktop
  fileSystem={fs}
  shortcuts={[]}
  fileShell={{
    root: "C:\\Workspace",
    initialFolder: "C:\\Workspace\\Documents",
    openFile: path => openInGuestEditor(path),
  }}
/>
```

`initialFolder` is a fallback for an application's directory suggestion.
`root` confines navigation to an existing guest folder. File system
providers remain responsible for enforcing access, including access by
guest code. `openFile` handles documents and returns a boolean. The
desktop launches executables directly. `icons` accepts image URLs keyed
by icon name and physical pixel size. Set `fileShell={false}` to disable
the built-in views.

For trusted installations, set `fileShell.contextMenuHandlers` to `32` or
`64` and supply a `registry` with the matching guest classes and COM
registrations. Right-clicking a selection or folder background starts a
short-lived guest of that architecture when handlers are registered.
It calls [IShellExtInit](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ishellextinit-initialize)
and [IContextMenu](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-icontextmenu-querycontextmenu)
inside a COM apartment. Solid displays standard items and submenus.
Owner-drawn items and dynamic menu messages are outside this interface.
This option is off by default. Extensions can use the same providers as
other guest programs, including file system, registry and network access.

An explicit `filePicker` overrides the desktop dialog and is also supported
by `runExecutable`. It receives a `GuestFilePickerRequest` and an `AbortSignal`.
Show the user only the allowed virtual files. Treat initial directories,
file names and filter labels as untrusted application input. Return
`{kind:"cancel"}` if the user cancels or the owner goes away. After a choice
return `{kind:"selected", path}` with an absolute guest path and, if changed,
the one-based `filterIndex`. For multiple selection, put other paths from the
same directory in `additionalPaths`. Set `writable` only after checking the destination
and `overwriteConfirmed` only after the user explicitly approves replacement.
The application writes the selected file.

Dialogs with guest `IFileDialogEvents` subscribers pass a third argument,
`notify`. Await `folderChanging` before navigating and `fileOk` before
returning the selection. Keep the dialog open on `"refuse"` and stop on
`"close"` or abort. Report `folderChange`, `selectionChange` and `typeChange`
as the view changes. For an existing save target, send `overwrite` first.
The built-in desktop dialog handles these events on the caller's COM thread.

For guest `CryptProtectData` and `CryptUnprotectData`, pass a non-extractable
AES-GCM-256 `CryptoKey` with encrypt and decrypt usage as `dataProtectionKey`.
Reuse the same key only for launches sharing a virtual profile. The blob
format belongs to Execute and is incompatible with Windows DPAPI. Discarding
the key makes previously protected data unreadable.

For packaged Windows apps, pass the host's registered package name and ordered
search paths to `readRegisteredPackage(fs, exe, fullName, paths, { registry, signal })`
and set the return value as the shortcut's `packageData`. Only use this for an
executable identified by the host's app registration. The optional fifth argument
lets Execute check the current account's Local AppData path and use existing
package directories reported by `fs.stat`. Windows Terminal needs its package
storage at startup. Hosts with native package data can supply the resolved
paths directly in `packageData`.

The manifest must declare the launch EXE exactly once. The host supplies the
registered graph, including its owner, even for an EXE in a subdirectory.
AMD64 packages use their declared Windows App Runtime when present. When the
package has no runtime dependency, only requests for the dispatcher and its
framework helper can fall back to the current account’s registered runtimes.
An ordinary file launch does not trigger package discovery.

Paths are absolute Windows drive paths. Implement case-insensitive lookup. The EXE starts in its containing directory unless `cwd` is supplied, and can use synchronous `CreateFileA/W`, `ReadFile`, `WriteFile`, and `CloseHandle`. Reuse the same `memoryFileSystem()` instance to retain changes between launches. To retain changes after a page reload, provide a persistent adapter. Windows file sharing checks apply to launches sharing the same adapter in this page.

AMD64 applications can associate an overlapped disk handle with an I/O
completion port. Disk transfers finish inline and publish their byte count
before posting to the port. Duplicated handles share the association and
the completion flags. A low bit set on the event suppresses that request's
completion packet.

Use `memoryFileSystem(initial, {trackTimes:true, watchChanges:true})` for
guest drives that need write timestamps and directory notifications.
Both options default to false. An application can open an existing
directory with `FILE_FLAG_BACKUP_SEMANTICS` and `FILE_LIST_DIRECTORY`
and call `ReadDirectoryChangesW`. The broker uses the adapter's
`watchDirectory` subscription, including between reads. See
[directory notification tests](tests/directory-watch.md) for the
supported events and completion modes.

AMD64 guests can create directories through the optional `createDirectory(path)` provider.
The in-memory filesystem implements this operation and exposes empty directories through
`stat(path)`. For `GetDiskFreeSpaceExW`, supply `diskSpace(directory)` with the available,
total and free byte counts as `bigint` values. The Windows development host reports the
volume containing the directory and permits directory creation inside its configured write root.

Use `memoryFileSystem(initial, {capacity: 1024 ** 3})` to give a guest
1 GiB of writable file storage. All drive letters on the adapter share the
quota. It counts the logical lengths of files, including initial contents,
and counts each hard-linked file once. Deleting the last link frees its space.
The adapter reports the remaining bytes through `diskSpace` and rejects
oversized writes with `QuotaExceededError` (`ERROR_DISK_FULL` in the guest).
Without a capacity, the adapter leaves space queries unsupported.

PE32 processes see the logical system directory as `C:\Windows\System32`.
File operations normally reach `C:\Windows\SysWOW64` in the provider.
`Sysnative` selects the native directory. Redirection also applies to
relative paths and child image lookup. A thread can temporarily change
it with the WOW64 file system redirection APIs.

For file handle information, the runtime requests
`stat(path, { temporary: true, volumeSerialNumber: true })`. A provider
can return the unsigned 32-bit volume serial number for files and
directories, including drive roots. This shares the volume identifier
with the guest. Omit the field to use the virtual drive identity.

When URLMON maps a local file to a security zone, it requests
`stat(path, { securityZone: true })`. Return a file with its effective Windows
`securityZone` (0 through 4), taking saved origin information into account.
If the zone is unknown, omit it. The guest then gets a failed lookup. The Windows
development host asks the .NET Framework for the zone of the corresponding file URL.

Serve the runtime assets from the same origin (`./execute-runtime/` by default) with the Wasm MIME type `application/wasm`. The browser requires WebAssembly memory64 and shared memory. Serve the page and Workers with these headers:

```http
Cross-Origin-Opener-Policy: same-origin
Cross-Origin-Embedder-Policy: require-corp
```

## Guest data protection

Applications that use `CryptProtectData` and `CryptUnprotectData` can
receive an isolated profile key through `ExecuteDesktop`. Create it once
per virtual profile and pass it as the `dataProtectionKey` prop.

```ts
const dataProtectionKey = await crypto.subtle.generateKey(
  {name: "AES-GCM", length: 256}, false, ["encrypt", "decrypt"],
);
```

Use a fresh key for a disposable filesystem. If you persist the profile,
retain its non-extractable `CryptoKey` across launches, for example in
IndexedDB. A new key cannot open previously protected values. All guest
applications given the same key can unprotect each other's profile data.
The blob format is specific to Execute. It cannot open data protected
by the host Windows account. With no profile key these calls return
`ERROR_NOT_SUPPORTED`. Same-process `CryptProtectMemory` has a separate
process-lifetime key.

## Network adapter

`ExecuteDesktop` accepts an optional `network: ExecuteNetwork` prop for both 32-bit and 64-bit guest Winsock. Passing the adapter lets guest programs resolve host names, dial TCP peers and exchange UDP datagrams from the adapter's network, including reachable private and loopback addresses. Only enable it for programs you trust. With no adapter, local guest IPv4 sockets still work and no host network requests are made.

An IPv4 TCP loopback listener can accept connections from other guest
processes in the same Execute session, including child processes. The
guest listener takes priority over the optional network adapter. Listening
does not open a port on the host or in other sessions.

The optional `network.getAdaptersInfo(signal)` callback supplies the IPv4 interfaces visible to `GetAdaptersInfo` and `GetAdaptersAddresses`. Only `GetAdaptersAddresses` includes software loopback interfaces of those two calls. `operStatus` supplies the Windows `IF_OPER_STATUS` value, which defaults to unknown (4). Winsock NLA enumerates non-loopback interfaces marked up (1), using the guest adapter name and description. Only include interface names, addresses and hardware identifiers that you intend to share with the guest. Omitting the callback leaves interface discovery empty, even when Winsock is connected.

`getaddrinfo` and `gethostbyname` use the supplied resolver. Guest listeners stay process-local. Outbound connections use ephemeral host ports, so the port returned by `getsockname` is local to the guest. The transport supports blocking and nonblocking calls, `select`, and synchronous scatter/gather I/O. AMD64 TCP streams also support event-based overlapped `WSARecv` and `WSASend`, `WSAGetOverlappedResult` and socket event selection. Socket completion routines and I/O completion ports are unsupported. TLS and certificate verification remain the responsibility of the guest. The adapter does not provide host listeners or WinINet requests.

AMD64 `GetAddrInfoW` and `GetAddrInfoExW` also use this resolver. The extended
API supports `NS_DNS` and `NS_ALL`, time limits, synchronous results and
overlapped lookups using a manual-reset event or a completion routine.
`GetAddrInfoExCancel` completes a pending request with `WSA_E_CANCELLED`.
An adapter lookup already in progress can finish in the background. Its
late result is discarded. The guest cannot select other namespace providers.

The bundled AMD64 `crypt32.dll` can decode X.509 certificates into temporary memory stores. Adding a certificate to a store does not establish trust. The bundled provider cannot build or validate Windows certificate chains. Requests that rely on that check can fail even after TCP connects.

Numeric IPv6 addresses may include a backend-supported zone suffix (for example, `fe80::1%3`). A TCP connection exposes readable and writable byte streams. Closing the writer sends FIN and leaves the reader open. Reader EOF leaves the writer open. Closing the connection or aborting its signal closes both. UDP preserves datagram boundaries and returns the sender's address on receive. UDP backends can expose `maxPayload` in bytes and must reject oversize sends. Successful sends do not confirm delivery. No listening, privileged binding, or Unix-domain sockets are part of this interface.

## Registry provider

`ExecuteDesktop` accepts an optional `registry: ExecuteRegistry` for reading
explicitly supplied registry data. The provider's `hasKey` and `readValue`
may be async; accesses receive an abort signal, a named hive, a relative key
path, and the 32-bit or 64-bit view. Return raw Windows value bytes alongside
the native `REG_*` type code. An empty value name selects a key's default value.

The initial process has `SystemDrive=C:`, `SystemRoot=C:\windows` and
`windir=C:\windows` even when the registry provider has no user profile.
If the registry supplies `USERPROFILE` under `HKCU\Volatile Environment`,
the initial process also gets that profile and paths such as `APPDATA`
and `LOCALAPPDATA` from the guest's User Shell Folders. Child processes
inherit these variables unless a caller supplies its own environment.
The processor environment variables describe the virtual CPU and the
guest's logical processor count. An initial x86 guest also sees
`PROCESSOR_ARCHITEW6432=AMD64`.
The shell resolves both `FOLDERID_Fonts` and `CSIDL_FONTS` to the guest's
`C:\windows\Fonts` directory. Supply font files through the file system.
An explicit child process environment is passed through unchanged.

AMD64 guests can load Advapi32 and use its text detection independently of the
registry provider. Registry operations need an explicitly supplied provider and
are limited to its keys, allowed access, and supported operations. Value payloads
are limited to 64 KiB. A provider can also supply `writeValue` to accept updates
on existing keys, `createKey` to create nonvolatile keys, and `deleteKey` to
delete keys without subkeys. Optional `enumerateValue`, `enumerateKey`, and
`queryKeyInfo` methods serve values, subkeys, and key metadata. AMD64 native
registry syscalls and Unicode Win32 registry APIs use the same provider.

Providers that enforce key visibility in `readValue` can set
`readValueChecksKey: true`. This lets locale and shell settings read a value
by its full path in one request. Each lookup still reads the current value.
Applications opening keys keep their ordinary handle and access checks.
With all four mutation methods available, `KEY_ALL_ACCESS` and `GENERIC_ALL`
request the full set of supported key and value operations. Explicit ACL and
registry link permissions remain unsupported. A read-only parent handle
cannot be used to acquire full access to a subkey.

Remote providers may also implement `enumerateValues` and `enumerateKeys`.
After a single lookup, the next consecutive index on the same open handle
can fetch up to 64 entries in native order. A shorter page is valid. Return an
empty array at the end. A seek, restart, close, or guest mutation discards
pending entries. Changes made outside the guest during an enumeration can
be visible on the next page or restart. Leave the batch methods undefined
to query the provider at every index.

## Graphics and Windows API coverage

AMD64 launches also bundle partial implementations of `comctl32.dll`, `comdlg32.dll`,
`propsys.dll`, `combase.dll`, `ole32.dll`, `dxgi.dll`, and `d3d9.dll`.
OLE32 forwards task-memory, GUID and COM error-info routines to COMBASE. DXGI reports the
browser WebGPU adapter when available. The supported D3D9 paths
load a WebGL2 renderer on demand in the server worker. Draws and uploads
stay there. The worker validates each draw immediately, checks WebGL driver
errors at least every 32 fixed-function draws and drains pending errors
before resource changes and presentation. The UI thread checks the window
and client size before displaying each completed frame. Vulkan applications
load the Win64 Vulkan driver, the WebGPU renderer and Execute's SPIR-V translator
on demand. The driver supports a subset of Vulkan and presents Win32 swap
chains to the owning process's windows. `browser/graphics/spirv` translates
binary SPIR-V directly to WGSL in JavaScript. Translation specializes the
selected entry point, recovers structured control flow and reflects the
bindings consumed by each stage. It uses WebGPU compute passes for geometry
shaders and vertex-stage storage writes. Buffer device addresses reference
guest Vulkan buffers through a GPU address table. Draws with emulated
stages can require an extra pass and indirect argument readback. Splitting
an active occlusion query across those passes is unsupported. Unsupported
instructions report the opcode and shader module at pipeline creation.
Interactive file selection requires a workspace picker.

On AMD64, the Direct3D 11 runtime translates supported DXBC shaders to WGSL
and submits them to WebGPU. It handles point, line and triangle lists, line
and triangle strips, indexed draws with strip cuts, dynamic vertex and index
data, multiple texture and sampler bindings, mipmaps, blending,
depth and stencil tests. A separate render thread can present to a window in
the same process. This is partial Direct3D coverage. Applications that require
unsupported formats, shader instructions or resource types may fail to render.

For sampled 2D textures, Execute sends BC1, BC2 and BC3 UNORM blocks to WebGPU
when the device supports `texture-compression-bc`. On other devices the renderer
loads Wine's block decoder from `d3d9-dxt.wasm` and expands the blocks before
upload. Both paths preserve the texture dimensions and supplied mip levels.
For 2D and 3D shader resources, typed sRGB variants of RGBA8, BGRA8, BC1,
BC2 and BC3 preserve the encoded bytes. WebGPU converts RGB to linear
values during sampling and leaves alpha unchanged, including when Wine
decodes the blocks. Reinterpreting a typeless resource as sRGB and drawing
to compressed or sRGB render targets are unsupported.

Direct3D 11 supports sampled 3D textures in R8, A8, RG8, RGBA8, BGRA8,
BC1, BC2 and BC3 UNORM formats and in R16, RG16 and RGBA16 FLOAT formats.
Uploads accept row and slice padding. Floating-point volumes use native
half-float WebGPU textures, so staging copies retain negative values and
values above one. A volume is limited to 16,777,216 texels and its base
level to 64 MiB. The runtime supports boxed updates and copies, staging
readback, dynamic write-discard mapping and
shader resource views over a range of mip levels. Pixel shaders can sample
these views with implicit or explicit mip levels, gradients or a mip bias.
They also support signed texel offsets on samples and integer-coordinate
loads, and can query view dimensions.
R8 volumes use one byte per texel. A8 uses the same storage on WebGPU devices
with `texture-component-swizzle` and falls back to expanded RGBA elsewhere.
Devices with `texture-compression-bc-sliced-3d` keep BC volumes compressed.
On other devices Wine decodes each slice, and the runtime keeps the original
blocks for byte-exact staging reads.

D3D11 render target views can address a range of slices within one mip of
an R8, RG8, RGBA8 or BGRA8 UNORM volume or an R16, RG16 or RGBA16 FLOAT
volume. A clear covers the selected range. Draws write to the first slice
of the view using WebGPU depth slices. On a volume created with both
render target and shader resource bindings and the GENERATE_MIPS flag,
GenerateMips filters the selected shader resource view's mip range on
the GPU. The format query advertises automatic mip generation only for
volume-only formats since 2D render targets currently have a single level.
Geometry shader layer selection and unordered access views are unsupported.

DirectSound uses Web Audio for PCM playback. Live writes to a looping buffer
are copied into a shared ring and mixed by an AudioWorklet. Serve the runtime
JavaScript files with a JavaScript MIME type, including `pcm-loop.js`. When
the browser disallows worklets, Execute falls back to buffer sources.

The x64 runtime offers one virtual WASAPI render endpoint through
`IMMDeviceEnumerator`. Shared-mode `IAudioClient` streams accept 48 kHz
stereo PCM16 or float32. `IAudioRenderClient` queues PCM with WinMM.
`IAudioClock` tracks completed buffers. Event callbacks and polling are
supported. The render endpoint does not provide exclusive access, loopback
or a microphone. Output timing depends on browser worker scheduling.

WinMM also provides a virtual MIDI output on x64. Short messages and
prepared long messages (up to 64 KiB) are copied to the Web Audio
synthesizer used by PE32 programs. The driver supports `MOM_OPEN`,
`MOM_DONE` and `MOM_CLOSE` notifications. The guest has no MIDI inputs
or direct access to hardware MIDI ports.

When a PE32 program imports both the bundled D3D9 device and a matching
Microsoft D3DX9 redistributable (SDK versions 24 through 31), Execute can
decode full DXT1, DXT3 and DXT5 surfaces into BGRA using Wine's block decoder
in WebAssembly. The SDK DLL still comes from the guest filesystem. Execute
checks its SHA-256 before selecting this path. Other formats, partial
updates, scaling, colour keys and dynamic lookups use the original SDK.
List the SDK DLL in `dllSearch.filesystemFirst` to use it for every call.

In `ExecuteDesktop`, the embedded desktop defines the guest monitor. The
work area excludes the taskbar. Resizing the desktop updates the monitor
metrics and sends `WM_DISPLAYCHANGE` to guest windows. A window receives
`WM_SIZE` when its client area changes. Fullscreen D3D9 devices and monitor-sized,
borderless DXGI popups cover the desktop and hide the taskbar. If the
application keeps its current back buffer, Execute scales the image to fit,
preserves its aspect ratio and maps pointer coordinates back to guest pixels.

PE32 D3D9 applications start in real time. To keep slow simulations from
spending each new frame catching up, Execute applies a 94 ms frame budget
after two consecutive presentations take longer than that and each includes
at least eight geometry draws. A faster or sparse frame, a device reset,
or inactivity restores wall speed. The idle timeout follows the last frame
interval multiplied by four, bounded to 5–30 seconds. Only frames with at
least 128 draws can qualify after a gap of five seconds or more. AMD64
launches keep real time by default.

Set `d3d9FrameBudgetMs` to `false` on `ExecuteDesktop` or the launch options
to keep real time, or set a fixed budget from 1 to 1000 ms to pace every
frame after the first successful presentation. While paced, guest time
advances normally through the budget and at 1/64 speed for the excess.
Queued OpenAL streams follow the measured guest speed. Static sounds and
other audio APIs use the device clock. Pacing changes simulation speed,
so measure rendered frames per wall second separately.

AMD64 guests can use Wine's OleAut32 BSTR, VARIANT lifetime and SAFEARRAY
routines, including the numbered exports used by packaged applications.
UIAutomationCore exposes the HWND host provider. Sechost parses SDDL
strings into security descriptors and binary SIDs.

The bundle includes Wine RPC UUID conversion, SHLWAPI path and URL routines,
CRYPT32 binary and text conversions, and UCRT memory, string, sorting, math
and exit-table routines. SHCore supplies in-memory streams, URLMon detects
MIME types, Version queries version-resource blocks, and BCrypt implements
guest-side hashing with SymCrypt. Kernel32 and KernelBase expose additional Wine
synchronization and mapping functions backed by the guest kernel. To look up
coverage for a specific application, run the [AMD64 import audit](../dev/README.md#auditing-guest-dlls).

## Package DLL search

Pass optional `dllSearch.packageCandidates` to `Execute` when your embedding
application knows the package graph for a guest app:

```ts
const dllSearch = {
  packageCandidates({ name }: { name: string }) {
    return packageRoots.map((root) => root + "\\" + name);
  },
};
```

Return absolute guest paths in precedence order, or an empty array to use only
the default search. Execute loads the first file it finds via `fileSystem`;
there is no need to send DLL bytes through the hook or modify the guest working
directory. The hook is optional and may be async. It is only used for DLL name
lookups, not explicit paths or ordinary file I/O.

For a DLL name in the compatibility bundle, Execute uses its own DLL without
calling the package hook or reading the guest filesystem. For unbundled names,
Execute checks the package candidates, private assembly redirects, the executable
directory, the guest system DLL directory (`System32` or `SysWOW64`), then the
working directory.

Execute reads direct, language-neutral private assembly references from the
executable's embedded manifest (resource 24, ID 1). It looks for `Name.manifest`
beside the executable and in the `Name` subdirectory. A matching `Name.dll`
takes precedence and stops this standalone manifest search. Only declared
DLL basenames in an assembly with a matching identity, version and architecture
are redirected. The lookup uses the guest file system and lasts for one
launch, including children running the same executable. It does not implement
WinSxS, policy redirects, signed dependencies or nested assemblies.
An embedding can explicitly opt specific DLL basenames into the old order via
`dllSearch.filesystemFirst`; a missing file then falls back to the bundle.
A System32 path also matches a bundled module already registered by basename.
Other explicit DLL paths still use the filesystem. Execute reports failed
reads and invalid DLLs.

For both PE32 and AMD64, `SetDefaultDllDirectories` controls the directories
searched for a named DLL. An explicit `LoadLibraryExW` directory mask
overrides the process default. Restricted searches skip the package callback
and working directory and use the selected application, user and system
directories. `AddDllDirectory` returns a cookie that `RemoveDllDirectory`
can revoke. With `LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR`, a fully qualified DLL's
own directory comes first for its imports.

For static PE32 imports, a Windows DLL listed in the Wine import catalog
without a bundled PE32 implementation skips the host `SysWOW64` copy.
This also applies to the import table of a DLL opened with `LoadLibrary`.
An application can still supply its own DLL. If none is found, known
functions fail on first use. Unknown imports fail at load time. Explicit
`LoadLibrary` calls and names in `dllSearch.filesystemFirst` still search
`SysWOW64`.

Reusing an already loaded DLL and substituting the API Set contract name still
happen before file search. This is a browser subset of Windows DLL search;
the search callback alone does not register a package or grant an app
identity. Use `packageData` for a registered executable.

## API set namespace

The optional `apiSetSchema: Uint8Array` prop supplies the raw v6 `.apiset`
namespace from `apisetschema.dll` (not the full PE file). AMD64 processes use its
contract-to-DLL mappings in place of the built-in Wine table, including for
delay imports, forwarders and `LoadLibrary`. For the appmodel runtime, GDI UAP
initialization and Shell Folders contracts, Execute routes the corresponding
Windows default providers to its KernelBase, GDI32 and Shell32. Importer-specific
mappings and explicit DLL paths stay intact. Child processes inherit the
same override. PE32 processes also use the supplied namespace and preserve
importer-specific mappings. The 32-bit loader redirects the selected host
to the corresponding PE32 implementation, including registry calls in Advapi32.
Omit the prop to keep the Wine default. Invalid data fails the launch. The namespace
must be at most 1 MiB. The schema does not provide DLL binaries, which still
come from the guest file system, or add package activation or WinRT support.

Portions of this software are copyright © 2025 The FreeType Project (https://freetype.org). All rights reserved. See `dist/assets/directwrite/FTL.TXT` for the FreeType license.

## Runtime files

The [build script](https://github.com/disjukr/execute/blob/main/lib/build.js)
compiles the guest libraries from Execute and pinned upstream sources.
These are partial Windows API implementations. A familiar filename identifies
an ABI that the guest expects. The npm package contains no DLLs copied from
a Windows installation. An embedding app can separately supply Windows files
or application dependencies through its own file system.

**What is `wow64host.exe`?** When you launch a 32-bit PE file,
[the loader](https://github.com/disjukr/execute/blob/main/lib/browser/run.js)
loads both that file and this helper into the emulated address space.
The helper translates 32-bit calls and arguments for the 64-bit guest
services. The [WOW64 build](https://github.com/disjukr/execute/blob/main/lib/wine/wow64/build.js)
links [host.c](https://github.com/disjukr/execute/blob/main/lib/wine/wow64/host.c)
with guest UI code and CPU transition routines from Wine. It uses
Execute-specific imports. Serve it as a static asset alongside the DLLs.
Do not launch it directly on Windows or copy any of these files into
Windows system directories.

### Guest DLLs, driver interface and bootstrap

The table gives the build or implementation directory for each image.
Within `lib/wine/dlls/` start with the matching `.c` and `.def` files and
`build.js`, which selects functions from `vendor/wine/dlls/`. The
`i386-` prefix distinguishes 32-bit implementations on disk. The loader
uses the usual Windows names inside the guest. All other PE files here
are AMD64, including the bootstrap used for 32-bit launches. Subdirectories
hold alternative providers selected by the runtime.

<!-- runtime-files -->
| Files in `dist/assets/` | Purpose | Source under `lib/wine/` |
| --- | --- | --- |
| `kernelbase.dll`, `kernelbase-936.dll`, `kernelbase-949.dll`, `kernelbase-950.dll` | Win32 file, thread, locale and resource APIs. The default image uses CP932. The variants use GBK, Korean and Big5 code pages. | `dlls/kernelbase.c` |
| `ucrtbase.dll` | C runtime, including allocation, strings, conversions, math and process startup. | `dlls` |
| `user32.dll`, `gdi32.dll` | Windows, messages and input, device contexts, bitmaps, drawing and fonts. | `dlls` |
| `msimg32.dll` | Forwards alpha blending, transparent bitmap copies and gradient fills to the guest GDI renderer. | `dlls` |
| `comctl32.dll`, `comdlg32.dll` | Common controls and file dialogs. | `comctl32-capsule`, `file-dialog` |
| `dwmapi.dll`, `uxtheme.dll` | Window composition attributes, frame metrics and themed controls. | `dlls` |
| `gdiplus.dll`, `i386-gdiplus.dll` | GDI+ bitmap, text and drawing operations. PNG decoding uses the libpng and zlib sources bundled with Wine. | `dlls/gdiplus.c`, `dlls/gdiplus-stream.h` |
| `dwrite.dll`, `directwrite/dwrite.dll` | DirectWrite text analysis and fonts. The larger provider includes Wine DirectWrite and FreeType for font files and glyph outlines. | `dlls/dwrite.c`, `dlls/dwrite` |
| `imm32.dll` | Per-thread input contexts, window associations, and ANSI and Unicode composition queries for guest applications. The browser handles the native IME and forwards committed text. | `dlls` |
| `msctf.dll`, `usp10.dll` | Text Services Framework and script shaping. | `dlls` |
| `bcp47langs.dll`, `elscore.dll`, `icu.dll` | Language tags and fallback, script recognition and Unicode processing. | `dlls`, `icu` |
| `uiautomationcore.dll` | Accessibility provider for guest windows. | `dlls` |
| `winspool.drv` | User-mode queries for the default printer and printer driver profile. | `print` |
| `shell32.dll`, `shlwapi.dll`, `shcore.dll` | Shell folders and items, queued same-volume file moves via `IFileOperation`, paths and URLs, streams and display helpers. | `dlls` |
| `shell-menu.exe`, `i386-shell-menu.exe` | Guest COM hosts for registered Explorer context menu handlers on AMD64 and x86. | `shell-extension` |
| `propsys.dll` | Property keys, property stores and PROPVARIANT operations. | `property-system` |
| `ole32.dll`, `combase.dll`, `wintypes.dll` | COM apartments, WinRT activation, object lifetime and runtime type names. OLE supports Unicode clipboard snapshots and same-thread drag sources and targets. | `winrt` |
| `oleaut32.dll`, `atl.dll` | Automation strings, VARIANTs, SAFEARRAYs and COM pointer helpers. | `dlls` |
| `oleacc.dll` | Window and client accessibility objects, class proxies with edit text support, in-process WM_GETOBJECT results and Wine's AccPropServices class factory. The property annotation methods remain unimplemented in Wine. | `dlls` |
| `coremessaging.dll` | Dispatcher queues for guest UI threads. | `dlls/coremessaging.c` |
| `rpcrt4.dll` | RPC runtime helpers including UUID conversion. | `dlls` |
| `sechost.dll`, `secur32.dll` | Security descriptor parsing and account-name queries. | `dlls` |
| `profapi.dll`, `userenv.dll` | User profile paths, environment and profile type queries, AppContainer SID derivation. | `dlls` |
| `psapi.dll`, `wtsapi32.dll` | Guest process and module information and session process enumeration. | `dlls` |
| `pdh.dll` | Performance counter queries, sample collection and formatted values. | `dlls/pdh.c` |
| `cfgmgr32.dll`, `powrprof.dll` | Device interface queries, power settings and notification registration. | `dlls` |
| `slc.dll`, `gameux.dll` | Product policy queries and Game Explorer COM interfaces. | `dlls` |
| `version.dll`, `cabinet.dll` | Version resources and Cabinet archive inspection and decompression. | `dlls` |
| `bcrypt.dll`, `cryptsp.dll` | Cryptographic primitives and hash contexts. | `dlls` |
| `bcryptprimitives.dll` | ProcessPrng uses the guest BCrypt random number provider. | `dlls/bcryptprimitives.c` |
| `ncrypt.dll` | Key storage provider handles and provider property queries and updates. | `dlls/ncrypt.c` |
| `crypt32.dll` | Binary and text conversions, X.509 decoding and temporary certificate stores. | `dlls/crypt32.c` |
| `iertutil.dll`, `urlmon.dll` | URI handling and MIME type detection. | `dlls/urlmon-build.js` |
| `setupapi.dll` | Enumerates the guest device namespace shared with Configuration Manager. | `dlls` |
| `winhttp.dll` | Reads per-user proxy settings from the guest registry. No HTTP transport. | `dlls` |
| `wininet.dll` | URL parsing, local WinINet sessions, HTTP handles, options and callbacks. HTTP sends report disconnected. | `dlls` |
| `wintrust.dll` | File policy and embedded certificate checks. A signature alone does not establish trust. | `dlls` |
| `dbghelp.dll` | PE header, section, RVA and directory lookup and process symbol options. | `dlls` |
| `mfplat.dll` | Media Foundation startup, clocks, memory buffers, media types, samples, stream descriptors, events and DXGI device managers. | `dlls/mfplat.c`, `dlls/mfplat-build.js` |
| `mf.dll` | Media Foundation capture device enumeration. The guest has no camera or microphone sources. | `dlls/mf.c` |
| `mmdevapi.dll` | Shared-mode WASAPI rendering, device enumeration, properties and audio clock. | `dlls` |
| `winmm.dll` | Waveform playback, pause and restart, MIDI output, multimedia timers, time queries and timer resolution. | `dlls`, `wow64` |
| `dinput8.dll`, `xinput1_3.dll`, `xinput1_4.dll`, `xinput9_1_0.dll` | DirectInput and XInput interfaces for guest input devices. | `dlls` |
| `hid.dll` | Wine HID report parsing and HID class requests for guest handles. The isolated desktop does not expose physical USB devices. | `dlls/hid-build.js` |
| `dsound.dll` | DirectSound software buffers and PCM playback through the browser audio output. | `dlls` |
| `ddraw.dll`, `d3d8.dll`, `d3d9.dll`, `opengl32.dll` | DirectDraw, legacy Direct3D and OpenGL entry points backed by the browser graphics implementation. | `d3d9` |
| `dxgi.dll`, `dcomp.dll` | Adapter and surface discovery and DirectComposition objects. | `dxgi`, `dlls/dcomp.c` |
| `d3d11/dxgi.dll`, `d3d11/dcomp.dll`, `d3d11/d2d1.dll` | WebGPU-backed swap chains, composition surfaces and Direct2D drawing. | `dxgi` |
| `d3d11/d3d10.dll`, `d3d11/d3d11.dll`, `d3d11/d3d12.dll` | Direct3D device entry points, resources and command submission. | `dxgi` |
| `windowscodecs.dll` | Windows Imaging Component factories, streams and image codecs. | `dlls/windowscodecs.c`, `dlls/windowscodecs-build.js` |
| `vulkan-1.dll` | Vulkan entry points and command encoding from unkernel's driver. | `vulkan` |
| `wow64host.exe` | AMD64 guest bootstrap that loads the x86 executable and handles 32/64-bit transitions. | `wow64/host.c` |
| `i386-ntdll.dll` | 32-bit native system and process queries, RTL bitmap operations, critical sections and exception handling. | `wow64/ntdll.c`, `wow64/system-information.h` |
| `i386-kernel32.dll`, `i386-advapi32.dll` | 32-bit module, thread, memory, file and registry interfaces. | `wow64` |
| `i386-kernelbase.dll` | Forwards 32-bit KernelBase entry points to Kernel32 and Advapi32. | `wow64/build.js` |
| `i386-msvcrt.dll` | 32-bit C runtime, including allocation, conversions and exception unwinding. | `wow64/msvcrt.c` |
| `i386-user32.dll`, `i386-gdi32.dll` | 32-bit window messages, controls and drawing. | `wow64` |
| `i386-comctl32.dll` | Window subclass callbacks and image lists for 32-bit controls. | `comctl32-subclass`, `wow64/imagelist-build.js` |
| `i386-dwmapi.dll`, `i386-uxtheme.dll` | Guest window composition settings, themed drawing and buffered painting. | `dlls/dwmapi.c`, `dlls/uxtheme.c` |
| `i386-imm32.dll`, `i386-msctf.dll` | Input contexts, composition queries and Text Services Framework objects. | `dlls/imm32.c`, `dlls/msctf.c` |
| `i386-uiautomationcore.dll` | Accessibility providers and UI Automation identifiers for 32-bit guest controls. | `dlls/uiautomationcore-build.js` |
| `i386-oleaut32.dll` | Automation strings, variants and arrays using 32-bit layouts. | `dlls/oleaut32-build.js` |
| `i386-urlmon.dll` | URI parsing, MIME type detection and URL security manager queries. | `dlls/urlmon.c`, `dlls/urlmon-uri.c`, `dlls/urlmon-security.c` |
| `i386-shell32.dll`, `i386-shfolder.dll`, `i386-shcore.dll`, `i386-shlwapi.dll`, `i386-version.dll` | 32-bit shell operations, special folders, streams, DPI queries, paths and file versions. | `wow64`, `dlls` |
| `i386-psapi.dll` | Queries the current 32-bit module list and guest process information. | `wow64`, `dlls/psapi.def` |
| `i386-wtsapi32.dll` | Lists processes in the guest session with 32-bit name and user SID pointers. | `wow64`, `dlls/wtsapi32.c` |
| `i386-bcrypt.dll` | 32-bit algorithm handles, hashing and random bytes from the guest BCrypt provider. | `wow64/crypto-host.h`, `dlls/bcrypt.c` |
| `i386-wintrust.dll` | Checks for an embedded PE certificate. Reports unsupported trust verification when it cannot validate the signature and certificate chain. | `dlls/wintrust.c`, `dlls/pe-certificate.h` |
| `i386-crypt32.dll` | Base64 conversion, certificate decoding and in-memory certificate stores for 32-bit callers. | `dlls`, `wow64` |
| `i386-cryptsp.dll` | 32-bit CryptoAPI verification contexts, hashing, random bytes, signature verification and key operations using the Wine provider. | `wow64`, `dlls/cryptsp.c` |
| `i386-ole32.dll`, `i386-combase.dll`, `i386-rpcrt4.dll` | 32-bit COM apartments, UUIDs, WinRT strings, in-process activation and interface marshaling for agile objects and local strong table references. Process registrations take priority. Unpackaged apps can also resolve DLL servers from the guest's 32-bit registry view. | `wow64`, `winrt` |
| `i386-dwrite.dll` | 32-bit Wine DirectWrite, including FreeType font parsing and glyph outlines. | `dlls/dwrite` |
| `i386-d3d9.dll`, `i386-dinput8.dll` | 32-bit Direct3D 9 rendering and DirectInput. | `d3d9`, `dlls` |
| `i386-oleacc.dll` | Standard window and client accessibility objects, class proxies and one-use in-process WM_GETOBJECT results. | `dlls/oleacc.c`, `wow64` |
| `i386-mfplat.dll` | Media Foundation clock, frame rate conversions, memory buffers and shared subranges. | `dlls/mfplat.c`, `wow64` |
| `i386-dsound.dll`, `i386-winmm.dll`, `i386-openal32.dll` | DirectSound, waveform and MIDI playback, timers and OpenAL voices. | `dlls`, `wow64` |
| `avicap32.dll` | Video capture window creation and guest driver discovery. | `dlls/avicap32.c` |
| `avrt.dll` | Multimedia thread registration and relative priority on guest threads. | `dlls/avrt.c` |
| `ws2_32.dll`, `wsock32.dll` | Local IPv4 sockets, waits and legacy Winsock calls. An optional host adapter provides DNS, outbound TCP and UDP. | `dlls` |
| `mpr.dll` | Network drive mapping and guest user queries. | `dlls/mpr.c` |
| `iphlpapi.dll` | Guest network interfaces, adapter addresses and network parameters. | `dlls/iphlpapi.c` |
| `netapi32.dll` | Guest user, workstation and workgroup queries and NetAPI buffer management. | `dlls/netapi32.c`, `wow64` |
| `i386-wkscli.dll`, `i386-netutils.dll` | Local workstation details from the guest computer name and OS version, and process-heap buffers used by NetAPI. Remote workstation queries are unsupported. | `wow64` |
| `i386-iphlpapi.dll`, `i386-ws2_32.dll`, `i386-wininet.dll` | Adapter discovery, 32-bit Winsock with the same optional host networking, and local WinINet handles. | `wow64` |

### WebAssembly, browser workers and data

| Files in `dist/assets/` | Purpose | Source relative to `lib/` |
| --- | --- | --- |
| `process.wasm` | Load the guest and dispatch Windows services. Contains Pulmu's compiler and common execution module. | `process`, `../pulmu`, `wine` |
| `process-server.wasm` | Manage processes, handles and waits across workers. | `wine/server` |
| `pulmu-compiler-worker.js` | Compile baseline and optimized modules for both x86 modes. | `../pulmu/runtime/js` |
| `pulmu-runtime.bin`, `pulmu-kernelbase.bin`, `pulmu-com.bin`, `pulmu-services.bin` | Load verified runtime and service DLL pages on demand. | `../pulmu/tier3/pack`, `wine` |
| `pulmu-desktop.bin`, `pulmu-graphics.bin`, `pulmu-fonts.bin` | Load verified UI and graphics DLL pages. | `../pulmu/tier3/pack`, `wine` |
| `pulmu-icu.bin` | Load the ICU page index and priority pages. | `../pulmu/tier3/pack`, `wine` |
| `pulmu-runtime-extra.bin`, `pulmu-kernelbase-extra.bin`, `pulmu-com-extra.bin`, `pulmu-services-extra.bin` | Additional runtime and service pages. | `../pulmu/tier3/pack`, `wine` |
| `pulmu-desktop-extra.bin`, `pulmu-graphics-extra.bin`, `pulmu-fonts-extra.bin` | Additional UI and graphics pages. | `../pulmu/tier3/pack`, `wine` |
| `pulmu-icu-extra.bin` | Additional ICU pages fetched in compressed ranges. | `../pulmu/tier3/pack`, `wine` |
| `d3d9-dxt.wasm` | Decode compressed texture blocks. | `wine/d3d9` |
| `vulkan.js` | Translate SPIR-V to WGSL, reflect pipeline bindings and render with WebGPU. | `browser/graphics/spirv`, `browser/graphics/vulkan-runtime.js` |
| `run.js`, `process-worker.js`, `server-worker.js`, `threads.js`, `process-services.js` | Load PE files, start workers and route requests between guest code and the browser. | `browser`, `build.js` |
| `amd64-imports.js`, `wow64-imports.js`, `api-set-schema.js`, `pe.js` | Resolve DLL imports, API sets and PE architecture. | `wine/spec.js`, `wine/wow64`, `browser` |
| `shell-watch-broker.js` | Forward directory changes from the supplied file system. | `browser/shell-watch-broker.ts` |
| `gdiplus-text.js` | Measure and draw text for GDI+. | `browser/gdiplus-text.js` |
| `pcm-loop.js` | Play live DirectSound buffer updates on the browser audio thread. | `browser/pcm-loop.js` |
| `d3d9-broker.js`, `d3d11/dxbc-worker.js`, `d3d11/sm4.js`, `d3d11/sm4-io.js` | Process Direct3D draw commands and translate shaders for browser graphics APIs. | `browser/graphics`, `wine/dxgi` |
| `webaudio-tinysynth.min.js` | Render MIDI in Web Audio. Copied from the webaudio-tinysynth dependency in pnpm-lock.yaml. | `build.js` |
| `directwrite/FTL.TXT` | FreeType license for the font provider. | `wine/dlls/dwrite` |
<!-- /runtime-files -->

The DXBC worker loads the bundled SM4/5 translator and returns WGSL and
shader reflection. See the [WebGPU checks](tests/fixtures/dxbc-webgpu/README.md)
for pixel comparisons and shader module tests.

### Verify a release

If you have version `0.1.11`, see [GitHub security advisory GHSA-rr7x-2gg5-2g7v](https://github.com/advisories/GHSA-rr7x-2gg5-2g7v)
for guidance on that release. The inventory and verification steps here
describe the current package.

1. Choose the exact package version. Its Git tag is `lib-v` followed by that
   version. The tag pins [Wine](https://github.com/wine-mirror/wine),
   [unkernel](https://github.com/pithings/unkernel) and
   [FreeType](https://github.com/freetype/freetype) as Git submodules.
   The Vulkan driver and WebGPU renderer come from unkernel. The
   [publish workflow](https://github.com/disjukr/execute/blob/main/.github/workflows/publish-lib.yml)
   builds from the tag and packs `lib/`. Component licenses are in `dist/licenses/`.
2. Check the npm tarball's SHA-512 integrity against your trusted lockfile.
   For individual files, the package includes `dist/SHA256SUMS`. Compare it
   with the checksum list for that exact build on the
   [releases page](https://github.com/disjukr/execute/releases).
   A checksum list shipped in the same archive can detect a changed file
   but cannot authenticate the archive on its own. A local rebuild may
   produce different bytes.
3. From the project containing `node_modules`, use these commands to check the
   files and identify the source without executing any guest binary.

```sh
(cd node_modules/@disjukr/execute && sha256sum -c dist/SHA256SUMS)
version=$(node -p "require('./node_modules/@disjukr/execute/package.json').version")
git clone --branch "lib-v$version" --recurse-submodules https://github.com/disjukr/execute.git execute-source
git -C execute-source submodule status
```

Inside `node_modules/@disjukr/execute` on macOS, use `shasum -a 256 -c dist/SHA256SUMS`. On Windows, use
`Get-FileHash .\dist\assets\user32.dll -Algorithm SHA256` in PowerShell
to check one file against the corresponding entry.

## License

Original Execute and Pulmu code is MIT-licensed, including the compiler and execution modules embedded in `process.wasm`.
The distributed `process.wasm` is GPL-3.0-only and `process-server.wasm` is LGPL-2.1-or-later. The Vulkan guest DLL uses unkernel's GPL-2.0-or-later driver. The WebGPU renderer uses its MIT-licensed JavaScript sources and Execute's SPIR-V translator. The package includes component notices and license texts in `dist/licenses/`.
