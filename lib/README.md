# @disjukr/execute

A Solid 2 desktop for running Windows executables in the browser. Run `pnpm dev` from `lib/` to open the file-picker demo.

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

Use the reactive `muted` prop to control sound. The `locale` prop selects the ANSI and OEM code pages and default resource language for new launches (`ja_JP`, `ko_KR`, `zh_CN`, or `zh_TW`). The library defaults to Japanese.

Supply a reactive shortcut list to update the desktop. Implement `onShortcutRename(path, label)` and `onShortcutRemove(path)` to enable those actions. Removing a shortcut leaves its file and any running process intact.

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
While a read-only handle excludes writes and replacement, Execute can reuse a single
64 KiB window for short reads. Handles that permit writers or replacement read live ranges.
A range read returns a fresh transferable `ArrayBuffer` of at most `count` bytes, shortened at EOF.
Both return `undefined` for a missing file and reject access failures. The adapter must apply the same path and access rules as `readFile`.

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

AMD64 guests can create directories through the optional `createDirectory(path)` provider.
The in-memory filesystem implements this operation and exposes empty directories through
`stat(path)`. For `GetDiskFreeSpaceExW`, supply `diskSpace(directory)` with the available,
total and free byte counts as `bigint` values. The Windows development host reports the
volume containing the directory and permits directory creation inside its configured write root.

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

## Network adapter (interface only)

`ExecuteDesktop` accepts an optional `network: ExecuteNetwork` prop. It is not called yet: the current Wine port does not implement Winsock networking. A future adapter can resolve host names, dial outbound TCP and open ephemeral UDP sockets through a host-provided transport.

Numeric IPv6 addresses may include a backend-supported zone suffix (for example, `fe80::1%3`). A TCP connection exposes readable and writable byte streams. Closing the writer sends FIN but does not stop the reader; reader EOF does not close the writer. Closing the connection or aborting its signal closes both. UDP preserves datagram boundaries and returns the sender's address on receive. UDP backends can expose `maxPayload` in bytes and must reject oversize sends; successful sends do not confirm delivery. No listening, privileged binding, or Unix-domain sockets are part of this interface.

### Registry provider

`ExecuteDesktop` accepts an optional `registry: ExecuteRegistry` for reading
explicitly supplied registry data. The provider's `hasKey` and `readValue`
may be async; accesses receive an abort signal, a named hive, a relative key
path, and the 32-bit or 64-bit view. Return raw Windows value bytes alongside
the native `REG_*` type code. An empty value name selects a key's default value.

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

Remote providers may also implement `enumerateValues` and `enumerateKeys`.
After a single lookup, the next consecutive index on the same open handle
can fetch up to 64 entries in native order. A shorter page is valid. Return an
empty array at the end. A seek, restart, close, or guest mutation discards
pending entries. Changes made outside the guest during an enumeration can
be visible on the next page or restart. Leave the batch methods undefined
to query the provider at every index.

## License

Original Execute code is MIT-licensed. The distributed `process.wasm` is GPL-3.0-only and `process-server.wasm` is LGPL-2.1-or-later. The Vulkan guest DLL and SPIR-V translator use unkernel's GPL-2.0-or-later code. The package includes component notices and license texts in `dist/licenses/`.


AMD64 launches also bundle partial implementations of `comctl32.dll`, `comdlg32.dll`,
`propsys.dll`, `combase.dll`, `ole32.dll`, `dxgi.dll`, and `d3d9.dll`.
OLE32 forwards task-memory, GUID and COM error-info routines to COMBASE. DXGI reports the
browser WebGPU adapter when available. The supported windowed D3D9 paths
load a WebGL2 renderer on demand in the server worker. Draws and uploads
stay there. The worker validates each draw immediately, checks WebGL driver
errors at least every 32 fixed-function draws and drains pending errors
before resource changes and presentation. The UI thread checks the window
and client size before displaying each completed frame. Vulkan applications
load the Win64 Vulkan driver, the WebGPU renderer and its Naga translator
on demand. The driver supports a subset of
Vulkan and presents Win32 swap chains to the owning process's windows.
Interactive file selection requires a workspace picker.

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
coverage for a specific application, run the [AMD64 import audit](../dev/README.md#auditing-amd64-guest-dlls).

### Package DLL search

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
Execute checks the package candidates, the executable directory, the guest
system DLL directory (`System32` or `SysWOW64`), then the working directory.
An embedding can explicitly opt specific DLL basenames into the old order via
`dllSearch.filesystemFirst`; a missing file then falls back to the bundle.
Explicit DLL paths still use the filesystem. Failed reads and invalid DLLs
are reported rather than silently falling back.
Reusing an already loaded DLL and substituting the API Set contract name still
happen before file search. This is a browser subset of Windows DLL search;
it does not add `PATH` lookup, Windows search-policy APIs/flags, MSIX
registration, or package identity/activation APIs.

### API set namespace

The optional `apiSetSchema: Uint8Array` prop supplies the raw v6 `.apiset`
namespace from `apisetschema.dll` (not the full PE file). AMD64 processes use its
contract-to-DLL mappings in place of the built-in Wine table, including for
delay imports, forwarders and `LoadLibrary`. For the appmodel runtime, GDI UAP
initialization and Shell Folders contracts, Execute routes the corresponding
Windows default providers to its KernelBase, GDI32 and Shell32. Importer-specific
mappings and explicit DLL paths stay intact. Child processes inherit the
same override. 32-bit guest behavior is unchanged. Omit the prop to keep the
Wine default. Invalid or unsupported data fails the launch; the namespace
must be at most 1 MiB. The schema does not provide DLL binaries, which still
come from the guest file system, or add package activation or WinRT support.

Portions of this software are copyright © 2025 The FreeType Project (https://freetype.org). All rights reserved. See `dist/assets/directwrite/FTL.TXT` for the FreeType license.
