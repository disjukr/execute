import { attachDirectoryWatchHost } from "./directory-watch-transport.ts";
import { prepareApiSetSchema } from "./api-set-schema.js";
import type { ExecuteDllSearch } from "./dll-search";
import { prepareLaunch, type LaunchSpec } from "./launch-spec";
import { guestFiles } from "./guest-files";
import { guestRegistry, type ExecuteRegistry } from "./registry";
import { readBytes, type ExecuteFileSystem } from "./file-system";
import type { RecentDocumentUpdate } from "./recent-documents";
import { isI386 } from "./pe.js";
import { createD3D9Runtime } from "./graphics/d3d9-runtime.js";
import { runProcessGroup } from "./process-group.js";

export type MenuItem = {
  text: string;
  flags?: number;
  id?: number;
  children?: MenuItem[];
  run?: () => void;
};
export type SurfaceOpen = {
  kind: "surfaceOpen";
  pid: number;
  hwnd: number;
  tid: number;
  title: string;
  style: number;
  exStyle: number;
  owner: number;
  element: HTMLElement;
  canvas: HTMLCanvasElement;
  caption: HTMLElement;
  setMaximized: (value: boolean, place?: () => void) => void;
  onPaint: (callback: () => void) => () => void;
  icon?: Uint8Array<ArrayBuffer>;
};
export type ShellEvent =
  | SurfaceOpen
  | { kind: "processStarted"; pid: number; path: string }
  | { kind: "processClosed"; pid: number }
  | { kind: "surfaceClosed" | "surfaceHidden" | "surfaceShown"; hwnd: number }
  | { kind: "dwmPeekPolicy"; hwnd: number; disabled: boolean }
  | { kind: "dwmCloak"; hwnd: number; cloaked: boolean }
  | { kind: "trayRemove"; key: string }
  | {
      kind: "trayIcon";
      key: string;
      tip: string;
      image?: Uint8Array<ArrayBuffer>;
    }
  | { kind: "popup"; tid: number; x: number; y: number; items: MenuItem[] }
  | { kind: "popupClosed"; tid: number }
  | { kind: "drained" };
export type SendCommand = (
  command:
    | { kind: "activate" | "deactivate" | "close"; tid: number; hwnd: number }
    | { kind: "trayInput"; key: string; context: boolean; x: number; y: number }
    | { kind: "popupResult"; tid: number; id: number },
) => void;
const locales = {
  ko_KR: [949, "euc-kr"],
  ja_JP: [932, "shift_jis"],
  zh_CN: [936, "gbk"],
  zh_TW: [950, "big5"],
} as const;
export type ExecuteLocale = keyof typeof locales;

interface LaunchOptions {
  display: HTMLElement;
  assetsURL?: string | URL;
  locale?: ExecuteLocale;
  audioState?: EventTarget;
  isMuted?: () => boolean;
  fileSystem: ExecuteFileSystem;
  registry?: ExecuteRegistry;
  dllSearch?: ExecuteDllSearch;
  apiSetSchema?: Uint8Array;
  signal: AbortSignal;
  onShellEvent: (event: ShellEvent, send: SendCommand) => void;
  updateRecentDocuments?: (update: RecentDocumentUpdate) => boolean | Promise<boolean>;
  onOutput?: (chunk: Uint8Array) => void;
}

/** Run a Windows executable in an isolated browser process group. */
export async function runExecutable(
  spec: LaunchSpec,
  {
    display,
    assetsURL = "./execute-runtime/",
    locale = "ja_JP",
    audioState,
    isMuted,
    fileSystem,
    registry,
    dllSearch,
    apiSetSchema,
    signal,
    onShellEvent,
    updateRecentDocuments,
    onOutput = () => {},
  }: LaunchOptions,
) {
  if (!globalThis.crossOriginIsolated) {
    throw new Error(
      "Execute requires a cross-origin isolated page (COOP: same-origin and COEP: require-corp).",
    );
  }
  // Keep the launch input stable even if reading the executable is asynchronous.
  const schema = apiSetSchema === undefined ? undefined : prepareApiSetSchema(apiSetSchema);
  const { path, cwd, commandLine, packageData } = prepareLaunch(spec);
  const base = new URL(assetsURL, document.baseURI);
  if (!base.pathname.endsWith("/")) base.pathname += "/";
  signal.throwIfAborted();
  const image = await readBytes(fileSystem, path);
  signal.throwIfAborted();
  if (!image) throw Error("Executable not found: " + path);
  const libraries = [
    "kernelbase.dll",
    "user32.dll",
    "gdi32.dll",
    "dwmapi.dll",
    "shell32.dll",
  ];
  if (isI386(image)) {
    libraries.push(
      "wow64host.exe",
      ...[
        "kernel32",
        "user32",
        "gdi32",
        "dsound",
        "winmm",
        "shell32",
      ].map((name) => "i386-" + name + ".dll"),
    );
  } else {
    libraries.push("dcomp.dll", "comctl32.dll", "comdlg32.dll", "propsys.dll",
      "combase.dll", "ole32.dll", "dxgi.dll", "d3d9.dll");
  }
  async function fetchAsset(name: string) {
    const asset = name === "kernelbase.dll" && locale !== "ja_JP" ? "kernelbase-" + locales[locale][0] + ".dll" : name;
    const response = await fetch(new URL(asset, base), { signal });
    if (!response.ok)
      throw Error(
        "Could not load " + response.url + " (HTTP " + response.status + ")",
      );
    return response;
  }
  const [module, dlls] = await Promise.all([
    fetchAsset("process.wasm").then((response) =>
      WebAssembly.compileStreaming(response),
    ),
    Promise.all(
      libraries.map(async (name) => [
        name,
        new Uint8Array(await (await fetchAsset(name)).arrayBuffer()),
      ]),
    ),
  ]);
  signal.throwIfAborted();
  const watchChannel = typeof fileSystem.watchDirectory === "function" ? new MessageChannel() : undefined;
  const watchHost = watchChannel && attachDirectoryWatchHost(watchChannel.port1,fileSystem);
  const d3d9 = isI386(image) ? undefined : createD3D9Runtime();
  return runProcessGroup(
    module,
    { ...Object.fromEntries(dlls), [path]: image },
    path,
    onOutput,
    {
      display,
      d3d9,
      baseURL: base,
      encoding: locales[locale][1],
      audioState,
      isMuted,
      commandLine,
      cwd,
      packageData,
      signal,
      onShellEvent,
      updateRecentDocuments,
      guestFiles: guestFiles(fileSystem),
      directoryWatchPort: watchChannel?.port2,
      directoryWatchHost: watchHost,
      revealFiles: fileSystem.revealFiles?.bind(fileSystem),
      statFile: fileSystem.stat?.bind(fileSystem),
      dllSearch,
      apiSetSchema: schema,
      guestRegistry: registry ? guestRegistry(registry, signal) : undefined,
      readFile: (path: string) => readBytes(fileSystem, path),
    },
  );
}
