import { withAppSdkDispatcher } from "./package-dispatcher";
import { attachDirectoryWatchHost } from "./directory-watch-transport.ts";
import { prepareApiSetSchema } from "./api-set-schema.js";
import type { ExecuteDllSearch } from "./dll-search";
import { prepareLaunch, type LaunchSpec } from "./launch-spec";
import { guestFiles } from "./guest-files";
import { guestRegistry, type ExecuteRegistry } from "./registry";
import { guestPrint } from "./guest-print.mjs";
import { readBytes, type ExecuteFileSystem } from "./file-system";
import type { RecentDocumentUpdate } from "./recent-documents";
import { isI386 } from "./pe.js";
import { amd64Libraries } from "./amd64-libraries.js";
import { createCompositionGpu } from "./graphics/composition-webgpu.js";
import { renderCompositionEffect } from "./graphics/composition-effects.js";
import { GraphicsError } from "./graphics/contract.js";
import { createD3D11Runtime } from "./graphics/d3d11-runtime.js";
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
  /** Includes child exits even when the launcher returns success. */
  | { kind: "processClosed"; pid: number; code: number; error?: string }
  | { kind: "surfaceClosed" | "surfaceHidden" | "surfaceShown"; hwnd: number }
  | { kind: "surfaceMinimized"; hwnd: number; minimized: boolean }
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

export interface ExecutePrinter {
  name: string;
  paperWidthTenthMm: number;
  paperHeightTenthMm: number;
  margins: { left: number; top: number; right: number; bottom: number };
  xDpi: number;
  yDpi: number;
  openPDF(title: string, signal: AbortSignal): Promise<{
    write(bytes: Uint8Array): void | Promise<void>;
    close(): void | Promise<void>;
    abort(reason: unknown): void | Promise<void>;
  } | undefined>;
}

interface LaunchOptions {
  openGuestUri?: (uri: string) => boolean | Promise<boolean>;
  printer?: ExecutePrinter;
  display: HTMLElement;
  assetsURL?: string | URL;
  locale?: ExecuteLocale;
  /** Slow guest monotonic time beyond this D3D9 frame budget, in milliseconds. Disabled by default. */
  d3d9FrameBudgetMs?: number;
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
    d3d9FrameBudgetMs,
    audioState,
    isMuted,
    fileSystem,
    registry,
    printer,
    dllSearch,
    apiSetSchema,
    signal,
    openGuestUri,
    onShellEvent,
    updateRecentDocuments,
    onOutput = () => {},
  }: LaunchOptions,
) {
  if (d3d9FrameBudgetMs !== undefined &&
      (!Number.isFinite(d3d9FrameBudgetMs) || d3d9FrameBudgetMs < 1 || d3d9FrameBudgetMs > 1000)) {
    throw new RangeError("d3d9FrameBudgetMs must be between 1 and 1000 milliseconds");
  }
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
  const libraries = isI386(image) ? [
    "kernelbase.dll",
    "user32.dll",
    "gdi32.dll",
    "dwmapi.dll",
    "shell32.dll",
    "combase.dll",
    "rpcrt4.dll",
    "ucrtbase.dll",
    "shlwapi.dll",
    "version.dll",
  ] : [...amd64Libraries];
  const family = packageData?.packageFamilyName.toLowerCase();
  const needsDispatcher = family === "microsoft.windowscalculator_8wekyb3d8bbwe" ||
    family === "microsoft.windowsterminal_8wekyb3d8bbwe" || family === "microsoft.windowsterminalpreview_8wekyb3d8bbwe";
  if (!isI386(image) && registry && needsDispatcher) {
    dllSearch = await withAppSdkDispatcher(registry, dllSearch, signal);
  }
  if (!isI386(image) && (dllSearch?.useAppSdkDispatcher || packageData?.packageDirectories?.some(
    entry => /^Microsoft\.WindowsAppRuntime\./i.test(entry.fullName),
  ))) libraries.push("coremessaging.dll");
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
        "ole32",
        "rpcrt4",
        "advapi32",
        "shfolder",
        "shlwapi",
        "iphlpapi",
        "version",
        "dinput8",
        "d3d9",
        "ws2_32",
        "wininet",
        "msvcrt",
      ].map((name) => "i386-" + name + ".dll"),
    );
  }
  const preferD3D11 = !isI386(image) && (needsDispatcher ||
    family === "microsoft.windowsnotepad_8wekyb3d8bbwe");
  let d3d11: Awaited<ReturnType<typeof createD3D11Runtime>> | undefined;
  if (spec.d3d11Preview ?? preferD3D11) {
    if (isI386(image)) throw Error("Browser D3D11 requires an AMD64 executable");
    try {
      d3d11 = await createD3D11Runtime(base);
    } catch (error) {
      // An explicit request must surface setup failures. Automatic selection
      // can still use the system driver when the browser has no GPU device.
      if (spec.d3d11Preview || !(error instanceof GraphicsError) ||
          !["unsupported", "backend-failure"].includes(error.code)) throw error;
    }
  }
  const preview = !!d3d11;
  if (preview) libraries.push("d3d10.dll", "d3d11.dll", "d2d1.dll");
  async function fetchAsset(name: string) {
    // Packaged XAML and browser Direct2D need the Wine layout and rasterization stack.
    if ((packageData || preview || registry?.enumerateValue) && name === "dwrite.dll") name = "directwrite/dwrite.dll";
    if (preview && (name === "dxgi.dll" || name === "d3d10.dll" || name === "d3d11.dll" || name === "dcomp.dll" || name === "d2d1.dll")) name = "d3d11/" + name;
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
      libraries.map(async (name) => {
        // Keep one private, read-only copy per launch. The broker and all
        // child processes can parse the same PE bytes before mapping them
        // into separate writable guest address spaces.
        const source = await (await fetchAsset(name)).arrayBuffer();
        const bytes = new Uint8Array(new SharedArrayBuffer(source.byteLength));
        bytes.set(new Uint8Array(source));
        return [name, bytes] as const;
      }),
    ),
  ]).then(result => {
    signal.throwIfAborted();
    return result;
  }).catch(error => {
    d3d11?.dispose();
    throw error;
  });
  const watchChannel = typeof fileSystem.watchDirectory === "function" ? new MessageChannel() : undefined;
  const watchHost = watchChannel && attachDirectoryWatchHost(watchChannel.port1,fileSystem);
  const d3d9 = createD3D9Runtime(async () =>
    (await WebAssembly.instantiateStreaming(fetchAsset("d3d9-dxt.wasm"))).instance);
  return runProcessGroup(
    module,
    { ...Object.fromEntries(dlls), [path]: image },
    path,
    onOutput,
    {
      display,
      d3d9,
      d3d9FrameBudgetMs,
      d3d11,
      runtimeVulkan: !isI386(image),
      runtimeD3D11: preview,
      d3d11Status: d3d11?.statusWord,
      testGraphicsTransfer: d3d11?.transfer,
      testGraphicsSnapshots: d3d11?.snapshots,
      testD3D11ReadbackFixture: preview,
      testDxgiHwndFixture: preview,
      createCompositionGpu,
      renderCompositionEffect,
      baseURL: base,
      codePage: locales[locale][0],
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
      openGuestUri,
      revealFiles: fileSystem.revealFiles?.bind(fileSystem),
      statFile: fileSystem.stat?.bind(fileSystem),
      dllSearch,
      apiSetSchema: schema,
      guestRegistry: registry ? guestRegistry(registry, signal) : undefined,
      guestPrinter: printer ? guestPrint(printer, signal) : undefined,
      readFile: (path: string, transfer?: ArrayBuffer[]) => readBytes(fileSystem, path, transfer),
    },
  );
}
