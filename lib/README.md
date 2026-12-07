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

Use the reactive `muted` prop to control sound. The `locale` prop selects the ANSI code page and default resource language for new launches (`ja_JP`, `ko_KR`, `zh_CN`, or `zh_TW`). The library defaults to Japanese.

Supply a reactive shortcut list to update the desktop. Implement `onShortcutRename(path, label)` and `onShortcutRemove(path)` to enable those actions. Removing a shortcut leaves its file and any running process intact.

Pass `autoLaunch={path}` to launch a shortcut automatically. The path is matched case-insensitively against the shortcut list. If the shortcut has not been supplied yet, the desktop waits for it. Automatic launch runs once per mounted desktop, leaving manual launches available. Omit the prop to keep the desktop manual-only.

A custom file system implements `readFile(path)` and returns a `Blob`, `Uint8Array`, or `undefined` for a missing file. Implement `writeFile(path, contents)` to allow creation and modification. It receives the complete replacement contents as a `Uint8Array`. Both methods can be asynchronous. Resolve a write once later reads will see the new contents, or reject it to report failure to the EXE.

Paths are absolute Windows drive paths. Implement case-insensitive lookup. The EXE starts in its containing directory and can use synchronous `CreateFileA/W`, `ReadFile`, `WriteFile`, and `CloseHandle`. Reuse the same `memoryFileSystem()` instance to retain changes between launches. To retain changes after a page reload, provide a persistent adapter. Windows file sharing checks apply to launches sharing the same adapter in this page.

Serve the runtime assets from the same origin (`./execute-runtime/` by default) with the Wasm MIME type `application/wasm`. The browser requires WebAssembly memory64 and shared memory. Serve the page and Workers with these headers:

```http
Cross-Origin-Opener-Policy: same-origin
Cross-Origin-Embedder-Policy: require-corp
```

## License

Original Execute code is MIT-licensed. The distributed `process.wasm` is GPL-3.0-only and `process-server.wasm` is LGPL-2.1-or-later. The package includes component notices and license texts in `dist/licenses/`.
