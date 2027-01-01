import { withAppSdkDispatcher } from "./package-dispatcher";
import { withPrivateAssemblies } from "./private-assemblies.ts";
import { attachDirectoryWatchHost } from "./directory-watch-transport.ts";
import { guestApiSet } from "./api-set-schema.js";
import type { ExecuteDllSearch } from "./dll-search";
import { prepareLaunch, type LaunchSpec } from "./launch-spec";
import { guestFiles } from "./guest-files";
import { guestRegistry, type ExecuteRegistry } from "./registry";
import { launchLocale, locales, type ExecuteLocale } from "./locale";
export type { ExecuteLocale } from "./locale";
import type { ExecuteNetwork } from "./network";
import { createGuestNetwork } from "./network-host.js";
import { guestPrint } from "./guest-print.mjs";
import type { GuestFilePickerProvider } from "./file-picker";
import { readBytes, type ExecuteFileSystem } from "./file-system";
import type { RecentDocumentUpdate } from "./recent-documents";
import { isI386 } from "./pe.js";
import { amd64Libraries } from "./amd64-libraries.js";
import { wow64Libraries } from "./wow64-libraries.js";
import { createCompositionGpu } from "./graphics/composition-webgpu.js";
import { renderCompositionEffect } from "./graphics/composition-effects.js";
import { GraphicsError } from "./graphics/contract.js";
import { createD3D11Runtime } from "./graphics/d3d11-runtime.js";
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
  | { kind: "surfaceClosed" | "surfaceHidden"; hwnd: number; hadFocus?: boolean }
  | { kind: "surfaceShown"; hwnd: number }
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
interface PulmuMetrics {
  timings:Record<string, number>;
  wasmBytes:number;
  browserMs:number;
  parallel?:number;
  queueMs?:number;
  dispatchMs?:number;
  checks?:number;
  writes?:number;
  instructions?:number;
  groups?:number;
  cachedInputs?:number;
  cachedSteps?:number;
  referencedInputBytes?:number;
  pointerLoops?:number;
  weightedBlocks?:number;
  slowBlocks?:number;
  weightedInstructions?:number;
  sampledBranches?:number;
  preferredPaths?:number;
  mixedBlocks?:number;
  mixedStack?:number;
  forwardedLoads?:number;
  reusedLoads?:number;
  integerPaths?:number;
  pathBlocks?:number;
  pathGuards?:number;
  pathLoops?:number;
  inductions?:number;
  sampledIndirect?:number;
  twoDestinations?:number;
  directDispatch?:number;
  guardedDispatch?:number;
  backwardDispatch?:number;
  generalDispatch?:number;
  /** Frame slots in the common entry and exit code across compiled modules. */
  frameInputs?:number;
  frameOutputs?:number;
  cachedBlocks?:number;
  cachedGroups?:number;
  restoredRanges?:number;
  x87Groups?:number;
  x87Steps?:number;
  wasmLocals?:number;
  indexedLabels?:number;
  mixedPolicy?:number;
  mixedCold?:number;
  mixedShape?:number;
  mixedBarrier?:number;
  mixedAddress?:number;
  mixedExtent?:number;
  mixedAccess?:number;
  mixedOverlap?:number;
  mixedEffect?:number;
  cachedMixed?:number;
  sampledLoops?:number;
  sampledTrips?:number;
  sustainedLoops?:number;
  unrolledLoops?:number;
  unrolledTrips?:number;
  unrolledDeadWrites?:number;
  nonCountedLoops?:number;
  shortLoops?:number;
  largeLoops?:number;
  effectLoops?:number;
  changedCounters?:number;
  restrictedLoops?:number;
  arrayLoops?:number;
  alignedArrays?:number;
  sampledArrays?:number;
  skippedArrays?:number;
  vectorReductions?:number;
  recordPaths?:number;
  recordBlocks?:number;
  recordCalls?:number;
  deadStores?:number;
  recordLoops?:number;
  advisedBlocks?:number;
  regionBlocks?:number;
  regionWeighted?:number;
  regionAdvised?:number;
  regionPaths?:number;
  avoidedMixed?:number;
  avoidedArrays?:number;
  failedGuards?:number;
  avoidedPaths?:number;
  profiledReadGroups?:number;
  profiledWriteGroups?:number;
  profiledSections?:number;
  profiledChecksSaved?:number;
  privateRecords?:number;
  privateChecksSaved?:number;
  privateSpanBlocks?:number;
  wideX87Groups?:number;
  wideX87Steps?:number;
  deferredPCs?:number;
  deferredFlagSets?:number;
  lazyFlagInputs?:number;
  branchLoops?:number;
  directCallChains?:number;
  orderedX87Windows?:number;
  forwardedX87Loads?:number;
  callerX87Frames?:number;
  wideX87Frames?:number;
  deferredX87Tags?:number;
  hoistedX87Guards?:number;
  loopBodies?:number;
  loopPacks?:number;
  workerStarts?:number;
  startupMs?:number;
  coldJobs?:number;
  preparedModules?:number;
  entrySetupMs?:number;
  reads?:number;
  loads?:number;
  stores?:number;
  helpers?:number;
  lookupMs?:number;
  blocks?:number;
  nodes?:number;
  live?:number;
  scans?:number;
  constants?:number;
  branches?:number;
  pruned?:number;
  loops?:number;
  reused?:number;
  transfers?:number;
  hoisted?:number;
  hoistedProbes?:number;
  guards?:number;
  memoryPhis?:number;
  subranges?:number;
  fallthroughs?:number;
}
/** Timings are in ms. Counters are cumulative per (group, pid, tid).
 * group identifies a traced launch, including its child processes.
 * serviceMs excludes reentrant guest CPU time.
 * Both clocks pause for broker and mapping waits on the process worker.
 * charged covers all CPU tiers, including REP iteration charges. */
export type PulmuEvent = {group:number; pid:number} & (
  /** One verified pack chunk for the process group (pid 0). Sizes in
   * bytes. Compressed counts response bytes once, including a full
   * response to a range request. Elapsed includes fetch and decoding. */
  | {kind:"pulmuPack"; name:string; extra:boolean; compressed:number; size:number; elapsed:number}
  /** One physical job in the shared pool (pid 0), independent of the
   * number of subscribers. Elapsed excludes queueing and disk reads. */
  | {kind:"pulmuJob"; elapsed:number; promotion:boolean; tier:"tier1"|"tier2";
     costMs?:number; savedMs?:number;
     metrics?:PulmuMetrics; subscribers?:number; sourceBytes?:number;
     outcome:"built"|"restored"|"unsupported"|"failed"|"unchanged"|"cancelled"|"abandoned"}
  | {kind:"pulmuStats"; tid:number; installed:number; calls:bigint; retired:bigint; charged:bigint;
     /** Execution profiles keep private translations and omit per-move counters. */
     traceMode?:"execution";
     /** Body timings for tiers 0..3, then 4x4 transitions in source order, then clock overhead. */
     timings?:{samples:number; ns:number; calls?:number; retired?:number}[];
     /** Only for builds with PULMU_X87_TRACE and runtime tracing enabled. */
     x87?:{mode:number; dropped:number;
       operations:{tier:number; opcode:number; cw:number; status:number; count:number; path:number;
         descriptor?:number; operands?:string[]}[];
       pairs:{from:{tier:number; opcode:number}; to:{tier:number; opcode:number};
         adjacent:boolean; count:number}[]}[];
     /** Per-CPU installations and directly entered functions. Binary
      * sizes exclude native code, engine metadata and guest RAM. */
     usage?:{entries:number; entered:number; functions:number; called:number;
       wasmBytes:number; calledBytes:number; unknownSizes:number;
       liveFunctions:number; liveBytes:number; fallbackFunctions:number; fallbackBytes:number;
       /** Private engine Wasm memory, including free allocator space. */
       engineBytes:number;
       snapshots:number; snapshotBytes:number; decoded:number; prepared:number;
       /** CPU-local asynchronous bodies. First and wait times sum over executed bodies. */
       baselines?:Partial<Record<"lookahead"|"pending"|"single",{
         functions:number; executed:number; bytes:number; unusedBytes:number;
         compileMs:number; unusedCompileMs:number; firstMs:number; waitMs:number;
         withinFrame:number; cached:number;
       }>>};
     /** Linked transfers are sampled. Register traffic counts 64-bit slots. */
     transfers?:{refills:number; revisits:number; revisited:number; samples:number;
       restores:number; saves:number; loaded:number; stored:number; trials:number; reverted:number;
       joinsRequested?:number; joinsInstalled?:number; joinCompileMs?:number;
       /** Tier 0 includes cold execution, already prepared code and JIT retries. */
       directCalls?:number; directRetired?:number; directSteps?:number;
       decodeBlocks?:number; decodeSteps?:number; decodeDeopt?:number; decodeCold?:number;
       decodeRetained?:number; decodeUncached?:number; uncachedSteps?:number;
       /** Retry counts include faults. A faulting instruction contributes no retired work. */
       budgetExits?:number; budgetRetired?:number; budgetRetryMs?:number;
       guardExits?:number; guardRetired?:number; guardRetryMs?:number;
       guardEligible?:number; guardRecompiled?:number; guardCompileMs?:number; guardRestored?:number;
       /** The attempted Tier 1 work is part of the guard totals, not an extra execution. */
       factExits?:number; factRedirected?:number; factAvailable?:number; factShort?:number;
       factAttempts?:number; factRetired?:number; factStalled?:number; factAgain?:number;
       x87Exits?:number; x87Retired?:number; x87RetryMs?:number;
       x87Eligible?:number; x87Recompiled?:number; x87CompileMs?:number;
       splitExits?:number; splitRetired?:number; splitRetryMs?:number;
       splitEligible?:number; splitRecompiled?:number; splitCompileMs?:number;
       /** Retired by prepared Tier 0 blocks. Pending, batched and bank counts are overlapping subsets. */
       prepared:number; pendingPrepared:number; batched:number; fullState:number; vectorState:number; systemState:number;
       replays:number; partialReplays:number; handlerAttempts:number;
       /** Completed sequences of prepared self-loop trips, plus sampled single trips. */
       completedLoops?:number; loopTrips?:number; maxTrips?:number; selfWork?:number;
       sampleRuns?:number; sampleSteps?:number; sampleJumps?:number; sampleBranches?:number;
       sampleCalls?:number; sampleReturns?:number; sampleIndirect?:number; sampleIndirectCalls?:number;
       sampleLoads?:number; sampleStores?:number; sampleGrouped?:number; sampleStackOps?:number;
       sampleCopies?:number; sampleAddresses?:number; sampleVector?:number; sampleGraphs?:number;
       sampleOther?:number; sampleTestBranches?:number; sampleMemBranches?:number; sampleLeaves?:number;
       sampleStackFields?:number; sampleAlu?:number;
       /** Nonblocking translation probes performed by grouped paths. */
       probeReadHits?:number; probeWriteHits?:number; probeBothHits?:number;
       probeReadMisses?:number; probeWriteMisses?:number; probeBothMisses?:number;
       /** Outlined memory moves only. Locality compares successive successful translations. */
       load1?:number; load2?:number; load4?:number; load8?:number; load16?:number;
       store1?:number; store2?:number; store4?:number; store8?:number; store16?:number;
       unaligned?:number; split?:number; tagHits?:number; readWriteHits?:number; pageFaults?:number;
       codeWrites?:number; samePage?:number; sameStripe?:number; readLocks?:number};
     edges?:{source:string;target:string;tier:number;samples:number;retired:number}[];
     hostWaits?:{operation:string;calls:number;ms:number;maxMs:number;
       /** D3D9 or OpenAL calls. The measured service spans are
        * contained in the worker waits, including synchronous replies. */
       commands?:{command:number;param?:number;calls:number;ms:number;serviceCalls:number;serviceMs:number}[];
       /** Wine object service time and completed waits on the broker clock. */
       broker?:{immediate:number;deferred:number;serviceMs:number;pendingMs:number;resumeMs:number;
         wakes:{source:string;calls:number;ms:number;maxMs:number}[]}
     }[];
     /** Asynchronous baseline requests per CPU. Delivery includes queue
      * and compilation. Link delay includes time parked after receipt. */
     baseline?:{worker:number;module:number;received:number;installed:number;failed:number;
       cancelled:number;superseded:number;compileMs:number;deliveryMs:number;linkDelayMs:number;
       memory:number;joined:number;sourceBytes:number;referenceBytes:number;
       queueMs:number;advanced:number;deferred:number;priced:number;expectedCostMs:number;expectedSavingsMs:number;
       earlyEntries:number;earlyPages:number};
     /** Cumulative samples by translation, on exit and periodically during execution. */
    entries?:{pc:bigint; instance?:number; image?:string; rva:number; tier:"tier1"|"tier2"|"aot"; cache?:string;
       /** Routing hint for an offline profile. Never authorizes a translation. */
       pageKey?:string;
       /** Local replacement of one failed binding. The resume PC can be inside the body. */
       repair?:{reason:"x87"|"split"|"guard"; fromTier:number; owner:string; failures:number; resume?:string};
       /** Per-thread function and installation order. Reinstalls count as new links. */
       bodyId?:number; bodyBytes?:number; links?:number; linkIndex?:number;
       /** Cumulative automatic promotion evidence for this baseline binding. */
       promotion?:Record<string,number>;
       callGroup?:{policy:string; target:string; site:string; size:number; visits:number;
         via?:string; prefix?:number; direct?:number; resumed?:number};
       /** Worker-local times. A short call that retired nothing has no firstMs.
        * Each block records PC, instructions, primary successor and side arm. */
       pathTiming?:{installedMs:number; firstMs?:number; closed:boolean; blocks:[string,number,string,number][];
          requestedMs?:number; visits?:number; taken?:number; costMs?:number; savedMs?:number;
          compileMs?:number; queueMs?:number};
       /** Page offset, instructions per block, completed visits and taken
        * branches (-1 for a block without a conditional transfer), and
        * optionally the high 12 bits of the baseline advice word. */
       blockCounts?:[number,number,number,number,number?][];
       /** As above, with an absolute PC on a page without a retired
        * binding of this body. Shared across all its public entries. */
       unlinkedBlocks?:[string,number,number,number,number][];
       /** Completed trips in this instrumented body's shared q global. */
       functionCommits?:number;
       functionPaths?:{started:number;ready:number;arms:[number,number][];reasons?:Record<string,number>};
       /** Shared prologue and epilogue slots. Excludes accesses inside individual blocks. */
       frameInputs?:number; frameOutputs?:number; wasmLocals?:number;
       timing?:{samples:number; ns:number; retired:number};
       /** Median ns per retired instruction in long runs of the same entry. */
       trial?:{before:number; after:number; reverted:boolean};
       /** Misses caused by an insufficient instruction budget. */
       shortBudget:bigint;
       calls:bigint; retired:bigint; misses:bigint; longest:bigint}[];
     cpuMs:number; serviceMs:number; installMs:number;
     builtinCalls:bigint; precompiledRetired:bigint; tier2Retired:bigint;
     misses:bigint; shortBudget:bigint; repairs:bigint; final:boolean}
);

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
  /** Explicitly scoped, guest-only modal file selection for this launch. */
  filePicker?: GuestFilePickerProvider;
  revealFiles?: ExecuteFileSystem["revealFiles"];
  display: HTMLElement;
  assetsURL?: string | URL;
  locale?: ExecuteLocale;
  /** Pace D3D9 beyond a frame budget in ms. PE32 auto-detects sustained slow rendering. False keeps wall time. */
  d3d9FrameBudgetMs?: number | false;
  /** Select passes per path (default), force page promotion (true), test paths or PE32 loops, or disable promotion (false). */
  tier2?: boolean | "loop" | "paths" | "auto";
  onPulmu?: (event: PulmuEvent) => void;
  /** With onPulmu, sample execution with private translations or also count adapter moves (default). */
  pulmuTrace?: "execution" | "full";
  audioState?: EventTarget;
  isMuted?: () => boolean;
  fileSystem: ExecuteFileSystem;
  readImage?: typeof readBytes;
  registry?: ExecuteRegistry;
  /** Optional per-profile, non-extractable AES-GCM-256 CryptoKey for guest
   * CryptProtectData. Reuse the key when reopening the same virtual profile.
   * Guest blobs are independent of Windows DPAPI and the host user account. */
  dataProtectionKey?: CryptoKey;
  network?: ExecuteNetwork;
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
    locale: requestedLocale,
    d3d9FrameBudgetMs,
    tier2,
    pulmuTrace,
    onPulmu,
    audioState,
    isMuted,
    fileSystem,
    readImage = readBytes,
    registry,
    dataProtectionKey,
    network,
    printer,
    filePicker,
    revealFiles,
    dllSearch,
    apiSetSchema,
    signal,
    openGuestUri,
    onShellEvent,
    updateRecentDocuments,
    onOutput = () => {},
  }: LaunchOptions,
) {
  if (d3d9FrameBudgetMs !== undefined && d3d9FrameBudgetMs !== false &&
      (!Number.isFinite(d3d9FrameBudgetMs) || d3d9FrameBudgetMs < 1 || d3d9FrameBudgetMs > 1000)) {
    throw new RangeError("d3d9FrameBudgetMs must be between 1 and 1000 milliseconds");
  }
  if (!globalThis.crossOriginIsolated) {
    throw new Error(
      "Execute requires a cross-origin isolated page (COOP: same-origin and COEP: require-corp).",
    );
  }
  // Keep the launch input stable even if reading the executable is asynchronous.
  const schema = apiSetSchema === undefined ? undefined : guestApiSet(apiSetSchema);
  const { path, cwd, commandLine, packageData } = prepareLaunch(spec);
  const base = new URL(assetsURL, document.baseURI);
  if (!base.pathname.endsWith("/")) base.pathname += "/";
  signal.throwIfAborted();
  // Both architectures use the same two modules. Overlap their downloads
  // and compilation with the executable read, including a remote provider.
  async function compileRuntime(name: string) {
    const response = await fetchAsset(name);
    return response.headers.get("content-type")?.toLowerCase() === "application/wasm"
      ? WebAssembly.compileStreaming(response)
      : WebAssembly.compile(await response.arrayBuffer());
  }
  const runtime = Promise.all([compileRuntime("process.wasm"), compileRuntime("process-server.wasm")]);
  // The file read or PE validation may fail before we join the downloads.
  // Keep the original promise so an asset error still rejects a valid launch.
  void runtime.catch(() => {});
  const [image, regionalSettings] = await Promise.all([
    readImage(fileSystem, path),
    launchLocale(requestedLocale, registry, signal),
  ]);
  signal.throwIfAborted();
  if (!image) throw Error("Executable not found: " + path);
  const {locale} = regionalSettings;
  const x86 = isI386(image);
  dllSearch = withPrivateAssemblies(path, image, x86, fileSystem, dllSearch, signal);
  const libraries = x86 ? [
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
    "wtsapi32.dll",
    "sechost.dll",
    "cryptsp.dll",
    "bcrypt.dll",
  ] : [...amd64Libraries];
  if (!x86) {
    dllSearch = withAppSdkDispatcher(packageData, registry, dllSearch, signal);
    if (dllSearch?.useAppSdkDispatcher) libraries.push("coremessaging.dll");
  } else {
    libraries.push(...wow64Libraries);
  }
  // A desktop program may resolve its graphics libraries at runtime. Select
  // the same provider for imported and delay-loaded DLLs, regardless of package.
  async function selectGraphics() {
    if (spec.d3d11Preview === false || (x86 && !spec.d3d11Preview)) return;
    if (x86) throw Error("Browser D3D11 requires an AMD64 executable");
    try {
      return await createD3D11Runtime(base);
    } catch (error) {
      if (spec.d3d11Preview || !(error instanceof GraphicsError) ||
          !["unsupported", "backend-failure"].includes(error.code)) throw error;
    }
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
  async function loadLibrary(name: string, asset = name) {
    // The broker and child processes can parse the same read-only PE image
    // before mapping it into separate writable guest address spaces.
    const source = await (await fetchAsset(asset)).arrayBuffer();
    const bytes = new Uint8Array(new SharedArrayBuffer(source.byteLength));
    bytes.set(new Uint8Array(source));
    return [name, bytes] as const;
  }
  // Fetch unrelated DLLs during adapter selection.
  const graphics = selectGraphics();
  const graphicsLibraries = new Set(["dxgi.dll", "dcomp.dll", "dwrite.dll"]);
  const [[module, serverModule], common, selected, d3d11] = await Promise.all([
    runtime,
    Promise.all(libraries.filter(name => !graphicsLibraries.has(name)).map(name => loadLibrary(name))),
    graphics.then(device => {
      signal.throwIfAborted();
      const names = libraries.filter(name => graphicsLibraries.has(name));
      if (device) names.push("d3d10.dll", "d3d11.dll", "d2d1.dll");
      return Promise.all(names.map(name => {
        if (name === "dwrite.dll")
          return loadLibrary(name, packageData || device || registry?.enumerateValue ? "directwrite/dwrite.dll" : name);
        return loadLibrary(name, device ? "d3d11/" + name : name);
      }));
    }),
    graphics,
  ]).then(result => {
    signal.throwIfAborted();
    return result;
  }).catch(error => {
    // A fetch may fail before requestDevice settles.
    void graphics.then(device => device?.dispose(), () => {});
    throw error;
  });
  const preview = !!d3d11;
  const dlls = [...common, ...selected];
  const watchChannel = typeof fileSystem.watchDirectory === "function" ? new MessageChannel() : undefined;
  const watchHost = watchChannel && attachDirectoryWatchHost(watchChannel.port1,fileSystem);
  return runProcessGroup(
    module,
    { ...Object.fromEntries(dlls), [path]: image },
    path,
    onOutput,
    {
      display,
      serverModule,
      runtimeD3D9: true,
      d3d9FrameBudgetMs: d3d9FrameBudgetMs ?? (x86 ? "auto" : undefined),
      d3d11,
      runtimeVulkan: !x86,
      tier2,
      pulmuTrace,
      onPulmu,
      runtimeD3D11: preview,
      d3d11Status: d3d11?.statusWord,
      testGraphicsTransfer: d3d11?.transfer,
      testGraphicsSnapshots: d3d11?.snapshots,
      testD3D11ReadbackFixture: preview,
      testDxgiHwndFixture: preview,
      createCompositionGpu,
      renderCompositionEffect,
      baseURL: base,
      regionalSettings,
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
      revealFiles: fileSystem.revealFiles?.bind(fileSystem) ?? revealFiles,
      statFile: fileSystem.stat?.bind(fileSystem),
      dllSearch,
      apiSetSchema: schema,
      guestRegistry: registry ? guestRegistry(registry, signal) : undefined,
      dataProtectionKey,
      guestNetwork: network ? createGuestNetwork(network, signal) : undefined,
      guestPrinter: printer ? guestPrint(printer, signal) : undefined,
      filePicker,
      readFile: (path: string, transfer?: ArrayBuffer[]) => readBytes(fileSystem, path, transfer),
    },
  );
}
