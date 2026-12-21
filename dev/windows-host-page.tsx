import { render } from "@solidjs/web";
import { createSignal, onCleanup, onSettled, Show } from "solid-js";
import {
  ExecuteDesktop, readRegisteredPackage, type ExecuteDllSearch, type ExecuteFileSystem, type ExecuteRegistry, type LaunchSpec,
  type RegistryKeyInfo, type RegistrySubkey,
} from "@disjukr/execute";
import "@disjukr/execute/style.css";
import "../src/style.css";
import { createPreviewIcons } from "../src/preview-icons";
import { guestScheme } from "./windows-protocol.ts";
import { wineGuiDllPath, wineGuiDlls, wineGuiNameFromPath } from "./windows-host-wine.ts";
import { stageRegisteredClasses, type RegisteredSource } from "../lib/wine/winrt/package-classes.mjs";

const endpoint = "/__execute_windows_host/";
const tokenKey = "execute.localWindowsHostToken";
const errorMessage = (error: unknown) => error instanceof Error ? error.message : String(error);
type HostConfig = { exe?: string; args?: string; writable: boolean; registryWritable: boolean; wineGui: boolean };
type HostLaunch = LaunchSpec & { packagePaths: string[]; classSources?: RegisteredSource[] };

function HostTest() {
  const [path, setPath] = createSignal("");
  const [args, setArgs] = createSignal("[]");
  const [error, setError] = createSignal("");
  const [output, setOutput] = createSignal("");
  const [exitCode, setExitCode] = createSignal<number>();
  const icons = createPreviewIcons();
  const [ready, setReady] = createSignal(false);
  const [busy, setBusy] = createSignal(false);
  const [launch, setLaunch] = createSignal<{
    id: number; spec: LaunchSpec; fileSystem: ExecuteFileSystem; registry: ExecuteRegistry;
    dllSearch: ExecuteDllSearch; apiSetSchema: Uint8Array;
  }>();
  const controller = new AbortController();
  onCleanup(() => controller.abort());
  const fragment = location.hash.slice(1);
  if (/^[A-Za-z0-9_-]{43}$/.test(fragment)) {
    sessionStorage.setItem(tokenKey, fragment);
    history.replaceState(null, "", location.pathname + location.search);
  }
  const token = sessionStorage.getItem(tokenKey);
  let writable = false;
  let registryWritable = false;
  let wineGui = false;
  let apiSetSchema: Uint8Array;
  let processScope: AbortController | undefined;
  let attempt = 0;
  onCleanup(() => processScope?.abort());
  async function post(operation: string, body?: BodyInit, signal = controller.signal, missing = false) {
    const response = await fetch(endpoint + operation, {
      method: "POST", body, signal, cache: "no-store", credentials: "omit",
      headers: { authorization: "Bearer " + token },
    });
    if (missing && response.status === 404) return undefined;
    if (!response.ok) throw Error(`Windows host ${operation.split("?")[0]}: ${await response.text()}`);
    return response;
  }
  async function protocolTarget(uri: string) {
    if (!guestScheme(uri)) return;
    const response = await post("protocol", JSON.stringify({ uri }), controller.signal, true);
    if (response) return (await response.json() as { path: string }).path;
  }
  async function start(executableInput = path(), argumentText = args()) {
    if (busy()) return;
    const id = ++attempt;
    setBusy(true);
    setError("");
    setExitCode(undefined);
    try {
      const protocol = guestScheme(executableInput);
      const exe = protocol ? await protocolTarget(executableInput) : executableInput;
      if (!exe) throw Error("No unique registered guest application");
      const argv: unknown = protocol ? [] : JSON.parse(argumentText);
      if (!Array.isArray(argv) || !argv.every((item) => typeof item === "string"))
        throw Error("Arguments must be a JSON array of strings");
      const response = await post("launch", JSON.stringify({ exe }));
      const { path: executable, cwd, packagePaths, packageData, classSources } = await response!.json() as HostLaunch;
      const fromPaths = new URLSearchParams(location.search).has("registeredPaths");
      const catalog = !fromPaths && packageData && classSources?.length
        ? await stageRegisteredClasses(packageData.packageFullName, executable, classSources) : undefined;
      setLaunch(undefined);
      setOutput("");
      processScope?.abort();
      const scope = new AbortController();
      processScope = scope;
      const denyWarp = new URLSearchParams(location.search).has("denyWarp");
      const blockedWarp = (path: string) => denyWarp && /(?:^|[\\/])d3d10warp\.dll$/i.test(path);
      const overlayRead = (path: string) => blockedWarp(path) || (wineGui && wineGuiNameFromPath(path));
      const fileSystem: ExecuteFileSystem = {
        async diskSpace(path) {
          const response = await post("disk-space?" + new URLSearchParams({path}), undefined, scope.signal, true);
          if (!response) return undefined;
          const {available, total, free} = await response.json();
          return {available: BigInt(available), total: BigInt(total), free: BigInt(free)};
        },
        async listDirectory(path) {
          const response = await post("list-directory?" + new URLSearchParams({path}), undefined, scope.signal, true);
          return response ? await response.json() : undefined;
        },
        async stat(path, fields) {
          if (wineGui && wineGuiNameFromPath(path)) return { kind: "file" };
          const query = new URLSearchParams({ path });
          if (fields?.temporary) query.set("temporary", "1");
          if (fields?.volumeSerialNumber) query.set("volumeSerialNumber", "1");
          if (fields?.driveType) query.set("driveType", "1");
          if (fields?.securityZone) query.set("securityZone", "1");
          const response = await post("stat?" + query, undefined, scope.signal, true);
          if (!response) return undefined;
          const metadata = await response.json();
          if (fields?.driveType || fields?.securityZone) return metadata;
          return { ...metadata, creationTime: BigInt(metadata.creationTime),
            lastAccessTime: BigInt(metadata.lastAccessTime), lastWriteTime: BigInt(metadata.lastWriteTime) };
        },
        async probeRead(path) {
          if (overlayRead(path)) {
            const data = await fileSystem.readFile(path);
            return data instanceof Blob ? data.size : data?.byteLength;
          }
          const response = await post("read?" + new URLSearchParams({ path, probe: "1" }), undefined, scope.signal, true);
          return response ? Number(await response.text()) : undefined;
        },
        async readRange(path, offset, count) {
          if (overlayRead(path)) {
            const data = await fileSystem.readFile(path);
            return data instanceof Blob ? data.slice(offset, offset + count).arrayBuffer()
              : data?.slice(offset, offset + count).buffer;
          }
          const query = new URLSearchParams({ path, offset: String(offset), count: String(count) });
          const response = await post("read?" + query, undefined, scope.signal, true);
          return response?.arrayBuffer();
        },
        async readFile(path) {
          if (blockedWarp(path)) {
            document.documentElement.dataset.warpRequested = "1";
            return undefined;
          }
          const dll = wineGui && wineGuiNameFromPath(path);
          if (dll) {
            const response = (await post("wine-gui?" + new URLSearchParams({ name: dll }), undefined, scope.signal))!;
            const digest = response.headers.get("X-Execute-Wine-DLL-SHA256");
            console.info("[execute-wine-gui]", path, digest);
            return response.blob();
          }
          return (await post("read?" + new URLSearchParams({ path }), undefined, scope.signal, true))?.blob();
        },
      };
      if (writable) fileSystem.writeFile = async (path, bytes) => {
        if (wineGui && wineGuiNameFromPath(path)) throw Error("The Wine GUI overlay is read-only");
        await post("write?" + new URLSearchParams({ path }), new Uint8Array(bytes), scope.signal);
      };
      if (writable) fileSystem.moveFile = async (source, destination, replaceExisting) => {
        if (overlayRead(source) || overlayRead(destination)) return "denied";
        const result = await post("move", JSON.stringify({ source, destination, replaceExisting }), scope.signal);
        return result!.json();
      };
      if (writable) fileSystem.deleteFile = async source => {
        if (overlayRead(source)) return "denied";
        const result = await post("delete", JSON.stringify({ source }), scope.signal);
        return result!.json();
      };
      if (writable) fileSystem.createDirectory = async path => {
        if (wineGui && wineGuiNameFromPath(path)) return "exists";
        const response = await post("mkdir?" + new URLSearchParams({path}), undefined, scope.signal, true);
        return response ? await response.json() : "missingParent";
      };
      const registry: ExecuteRegistry = {
        readValueChecksKey: true,
        async hasKey(key, signal) {
          return !!await (await post("registry/key", JSON.stringify(key), signal))!.json();
        },
        async readValue(key, name, signal) {
          const response = await post("registry/value", JSON.stringify({ ...key, name }), signal);
          const data = await response!.json() as { type: number; bytes: string } | null;
          return data ? { type: data.type, bytes: Uint8Array.fromBase64(data.bytes) } : undefined;
        },
        async enumerateValue(key,index,signal) {
          const response = await post("registry/enumerate-value",JSON.stringify({ ...key,index }),signal);
          const value = await response!.json() as { name:string; type:number; bytes:string } | null;
          return value ? { ...value,bytes:Uint8Array.fromBase64(value.bytes) } : undefined;
        },
        async enumerateKey(key,index,signal) {
          const response = await post("registry/enumerate-key",JSON.stringify({ ...key,index }),signal);
          const data = await response!.json() as (Omit<RegistrySubkey,"lastWriteTime"> & { lastWriteTime:string }) | null;
          return data ? { ...data,lastWriteTime:BigInt(data.lastWriteTime) } : undefined;
        },
        async queryKeyInfo(key,signal) {
          const response = await post("registry/key-info",JSON.stringify(key),signal);
          const data = await response!.json() as (Omit<RegistryKeyInfo,"lastWriteTime"> & { lastWriteTime:string }) | null;
          return data ? { ...data,lastWriteTime:BigInt(data.lastWriteTime) } : undefined;
        },
      };
      if (registryWritable) registry.writeValue = async (key, name, value, signal) => {
        await post("registry/write", JSON.stringify({
          ...key, name, type: value.type, bytes: value.bytes.toBase64(),
        }), signal);
      };
      const dllSearch: ExecuteDllSearch = fromPaths ? {
        packageCandidates: ({name}) => packagePaths.map(root => root + "\\" + name),
      } : {
        filesystemFirst: wineGui ? wineGuiDlls : undefined,
        packageCandidates: ({ name, executablePath }) => executablePath.toLowerCase() === executable.toLowerCase()
          ? [
            ...(wineGui && wineGuiDllPath(name) ? [wineGuiDllPath(name)!] : []),
            ...packagePaths.map((directory) => directory.replace(/\\+$/, "") + "\\" + name),
          ] : [],
      };
      const spec = { path: executable, cwd, args: argv,
        d3d11Preview: new URLSearchParams(location.search).has("d3d11Preview") ? true : undefined,
        packageData: packageData && catalog ? { ...packageData, winrtCatalog: catalog.bytes } : packageData };
      if (fromPaths && packageData) {
        const resolveStores = new URLSearchParams(location.search).has("packageStores");
        if (!resolveStores) delete fileSystem.probeRead;
        spec.packageData = await readRegisteredPackage(fileSystem, executable, packageData.packageFullName, packagePaths,
          resolveStores ? { registry, signal: scope.signal } : undefined);
      }
      setLaunch({ id, spec, fileSystem, registry, dllSearch, apiSetSchema });
    } catch (problem) { setError(errorMessage(problem)); }
    finally { setBusy(false); }
  }
  onSettled(() => {
    if (!token) { setError("Open the Windows host test URL printed by Vite."); return; }
    void (async () => {
      const config = await (await post("config"))!.json() as HostConfig;
      apiSetSchema = new Uint8Array(await (await post("apiset"))!.arrayBuffer());
      writable = config.writable;
      registryWritable = config.registryWritable;
      wineGui = config.wineGui;
      setPath(config.exe ?? "");
      if (config.args !== undefined) setArgs(config.args);
      setReady(true);
      if (config.exe) await start(config.exe, config.args ?? "[]");
    })().catch((problem) => setError(errorMessage(problem)));
  });
  return <>
    <header style={{ padding: "8px" }}>
      <form style={{ display: "flex", gap: "8px", "flex-wrap": "wrap" }}
        onSubmit={(event) => { event.preventDefault(); void start(); }}>
        <strong>Windows host test</strong>
        <label>EXE <input aria-label="Windows EXE path" size={48} value={path()}
          onInput={(event) => setPath(event.currentTarget.value)} /></label>
        <label>Args <input aria-label="Arguments (JSON)" value={args()}
          onInput={(event) => setArgs(event.currentTarget.value)} /></label>
        <button disabled={!ready() || busy() || !path()}>Run</button>
      </form>
      <Show when={error()}><pre role="alert" style={{ "white-space": "pre-wrap" }}>{error()}</pre></Show>
      <Show when={exitCode() !== undefined}>
        <p role={exitCode() === 0 ? "status" : "alert"}>Guest exited with code {exitCode()}.</p>
      </Show>
      <Show when={output()}><pre data-testid="guest-output" style={{ "white-space": "pre-wrap" }}>{output()}</pre></Show>
    </header>
    <main data-guest-package={launch()?.spec.packageData?.packageFamilyName}>
      <Show when={launch()} keyed>{(run) => {
        const decoder = new TextDecoder();
        let activation: string | undefined;
        return <ExecuteDesktop
          fileShell={{icons: icons()}}
          fileSystem={run.fileSystem} registry={run.registry} dllSearch={run.dllSearch}
          assetsURL="/execute-runtime/" apiSetSchema={run.apiSetSchema} autoRun={run.spec} shortcuts={[]}
          onError={(problem) => { if (run.id === attempt) setError(errorMessage(problem)); }}
          openGuestUri={async (uri) => {
            if (run.id !== attempt || activation) return false;
            const target = await protocolTarget(uri);
            if (!target || run.id !== attempt || activation ||
                target.toLowerCase() === run.spec.path.toLowerCase()) return false;
            activation = target;
            return true;
          }}
          onExit={(code) => {
            if (run.id !== attempt) return;
            // The test desktop has a single active process group. Wait for
            // the launcher to exit before replacing it with the package.
            if (activation && code === 0) void start(activation, "[]");
            else setExitCode(code);
          }}
          onOutput={(bytes) => {
            if (run.id === attempt)
              setOutput((previous) => (previous + decoder.decode(bytes, { stream: true })).slice(-8192));
          }}
        />;
      }}</Show>
    </main>
  </>;
}

if (import.meta.env.DEV && import.meta.env.MODE === "windows-host")
  render(() => <HostTest />, document.getElementById("app")!);
