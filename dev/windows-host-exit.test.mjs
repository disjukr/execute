import assert from "node:assert/strict";
import { execFileSync, spawn } from "node:child_process";
import { cp, mkdtemp, readdir, readFile, rm, stat, statfs, writeFile } from "node:fs/promises";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { setTimeout as sleep } from "node:timers/promises";
import { createServer } from "vite";
import { instrumentWorkers, startupReport } from "./windows-startup-profile.mjs";
import hostConfig from "./vite.config.ts";
import { guestScheme } from "./windows-protocol.ts";
import { checkNotepad, isPackagedNotepad } from "./windows-host-notepad.mjs";

const root = resolve(import.meta.dirname, "..");
const notepad = process.argv[2] === "--notepad" ? process.argv[3] ?? join(process.env.windir, "System32", "notepad.exe") : undefined;
if (process.platform !== "win32") throw Error("This test uses the Windows host dev entry point");
const spelling = process.argv[2] === "--spelling";
const calculatorModel = process.argv[2] === "--calculator-model";
const calculatorUI = process.argv[2] === "--calculator-ui";
const terminalTabs = process.argv[2] === "--terminal-tabs";
const terminalPowerShell = terminalTabs || process.argv[2] === "--terminal-powershell";
const terminalMenu = process.argv[2] === "--terminal-menu";
const terminalPanes = process.argv[2] === "--terminal-panes";
const terminalUI = terminalPanes || terminalMenu || terminalPowerShell || process.argv[2] === "--terminal-ui";
if (terminalUI && !process.argv[3]) throw Error(`${process.argv[2]} requires a WindowsTerminal.exe package path`);
const protocolHandoff = process.argv[2] === "--protocol-handoff";
if (protocolHandoff && (!guestScheme(process.argv[3]) || !process.argv[4]))
  throw Error("--protocol-handoff requires a bare scheme and the expected package family");
const calculatorHandoff = calculatorUI || calculatorModel || process.argv[2] === "--calculator-handoff";
const nativeRuntime = process.argv[2] === "--native-runtime";
const probe = nativeRuntime || calculatorHandoff || protocolHandoff || spelling || process.argv[2] === "--guest-probe";
if (probe && !nativeRuntime && !calculatorHandoff && !spelling && !process.argv[3]) throw Error("--guest-probe requires an executable path");
const expectedCode = probe && !nativeRuntime && !protocolHandoff ? Number(process.argv[4] ?? 42) : 0;
if (!Number.isInteger(expectedCode) || expectedCode < 0 || expectedCode > 0xffffffff)
  throw Error("Expected an unsigned guest exit code");
const packagedNotepad = notepad && isPackagedNotepad(notepad);
const debugCalculator = calculatorUI && process.env.EXECUTE_TEST_WIN32_DEBUG === "1";
const graphicsUI = calculatorUI || packagedNotepad || terminalUI;
const startup = process.env.EXECUTE_TEST_STARTUP && graphicsUI
  ? startupReport(process.env.EXECUTE_TEST_STARTUP, terminalUI ? "terminal" : calculatorUI ? "calculator" : "notepad") : undefined;
const defaultTimeoutMs = calculatorUI ? 480_000 : calculatorModel || packagedNotepad || terminalUI ? 180_000 : 40_000;
const maxGuestTimeoutMs = 600_000;
const configuredTimeout = process.env.EXECUTE_TEST_GUEST_TIMEOUT_MS;
const guestTimeoutMs = configuredTimeout === undefined ? defaultTimeoutMs : Number(configuredTimeout);
if ((probe || notepad || terminalUI) && configuredTimeout !== undefined &&
    (!/^\d+$/.test(configuredTimeout) || guestTimeoutMs < 1 || guestTimeoutMs > maxGuestTimeoutMs))
  throw Error(`EXECUTE_TEST_GUEST_TIMEOUT_MS must be an integer from 1 to ${maxGuestTimeoutMs}`);
const chromePath = process.env.EXECUTE_TEST_CHROME;
if (!chromePath) throw Error("Set EXECUTE_TEST_CHROME to the Chrome executable");
const zig = process.env.ZIG ?? "zig";
const scratch = await mkdtemp(join(tmpdir(), "execute-dev-exit-"));
const fixture = name => join(scratch, name);
const directCalculator = calculatorUI && process.env.EXECUTE_TEST_CALCULATOR_EXE;
const target = protocolHandoff ? fixture("protocol.exe") : terminalUI ? resolve(process.argv[3]) : calculatorHandoff ? directCalculator || join(process.env.windir, "System32", "calc.exe") : nativeRuntime ? fixture("native-runtime.exe") : spelling ? fixture("spelling.exe") : probe ? resolve(process.argv[3]) : notepad;
const missing = fixture("missing.exe");
let server, chrome, ws, saveStartup;
const originalLog = console.log;
try {
  if (calculatorModel) {
    // Keep the diagnostic COM module and its output entirely in the test directory.
    const { buildBuiltins } = await import("../lib/process/builtins-pe.js");
    const assets = fixture("public/execute-runtime");
    await cp(resolve(root, process.env.EXECUTE_TEST_PUBLIC_DIR ?? hostConfig.publicDir ?? "public", "execute-runtime"),
      assets, { recursive: true });
    buildBuiltins(zig,join(root,"vendor/wine"),scratch,{gatesOnly:true});
    execFileSync(process.execPath, [join(root,"lib/wine/winrt/build.js"), assets, "--runtime-only",
      fixture("guest-gui.obj"), "--calculator-model-test"], {stdio:"inherit",windowsHide:true});
    process.env.EXECUTE_TEST_PUBLIC_DIR = fixture("public");
  }
  if (spelling || nativeRuntime || protocolHandoff) {
    const stem = protocolHandoff ? "protocol" : spelling ? "spelling" : "native-runtime";
    const build = args => execFileSync(zig, args, {cwd:scratch, stdio:"inherit", windowsHide:true});
    const libraries = [
      ["kernel32",["ExitProcess",...(nativeRuntime ? ["CreateEventW","SetEvent","WaitForSingleObject",
        "RegisterWaitForSingleObject","UnregisterWaitEx"] : [])]],
      ...(protocolHandoff ? [["shell32",["ShellExecuteExW"]]] : spelling ? [["combase",["CoInitializeEx","CoCreateInstance","CoGetApartmentType","CoUninitialize","CoTaskMemFree"]]] : [
        ["user32", ["RegisterClassW","CreateWindowExW","DefWindowProcW","DestroyWindow",
          "SetWindowServicesDestroyCallback @2536 NONAME"]],
        ["sechost", ["ConvertStringSecurityDescriptorToSecurityDescriptorW"]],
        ["kernelbase", ["CreateFileMappingW","OpenFileMappingW","LocalFree","EnumSystemGeoID","CreateWellKnownSid","IsWellKnownSid","GetLogicalProcessorInformation","GetLastError","CreateMemoryResourceNotification","CloseHandle",
          "AddVectoredExceptionHandler","RaiseException","RemoveVectoredExceptionHandler",
          "GetLogicalDrives","GetLogicalDriveStringsW","GetVolumeNameForVolumeMountPointW","GetVolumePathNamesForVolumeNameW","CharLowerBuffW","CharLowerW","CharPrevW",
          "PathIsRootW","PathQuoteSpacesW","PathUnquoteSpacesW"]],
        ["ntdll",["RtlIsDosDeviceName_U","RtlQueryThreadPlaceholderCompatibilityMode","RtlSetThreadPlaceholderCompatibilityMode",
          "TpAllocWork","TpPostWork","TpWaitForWork","TpReleaseWork"]],
        ["urlmon",["CreateUri"]],
        ["iertutil",["PrivateCoInternetCombineIUri"]],
        ["oleaut32",["SysFreeString"]],
        ["shell32",["SHCreateItemFromParsingName","CreateStorageItemFromShellItem_FullTrustCaller_ForPackage"]],
        ["bcrypt", ["BCryptGenRandom","BCryptGetProperty"]],
        ["bcp47langs", ["Bcp47IsWellFormed","Bcp47Normalize","Bcp47GetIsoLanguageCode","Bcp47GetIsoScriptCode","Bcp47GetExtensionSubstring"]],
        ["combase", ["CreateStreamOnHGlobal","CoGetMarshalSizeMax","CoMarshalInterface","CoUnmarshalInterface","CoReleaseMarshalData",
          "RoInitialize","RoUninitialize","RoActivateInstance","CoRegisterInitializeSpy","CoRevokeInitializeSpy","RoGetApartmentIdentifier","CoCreateInstance",
          "WindowsCreateString","WindowsDeleteString","WindowsGetStringRawBuffer","RoRegisterActivationFactories","RoGetActivationFactory",
          "RoRevokeActivationFactories"]],
      ]),
    ];
    for (const [dll,names] of libraries) {
      await writeFile(fixture(dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
      build(["dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib"]);
    }
    build(["cc","-target","x86_64-windows-gnu","-Os","-ffreestanding","-fno-stack-protector",
      ...(protocolHandoff ? ['-DTEST_PROTOCOL=L"' + process.argv[3] + '"'] : []),
      "-c",join(import.meta.dirname,"windows-host-"+stem+".c"),"-o",stem+".obj"]);
    build(["lld-link","/machine:x64","/subsystem:console","/nodefaultlib","/entry:start",
      stem+".obj",...libraries.map(([name]) => name+".lib"),"/out:"+stem+".exe"]);
  }
  if (!target) {
    await writeFile(fixture("kernel32.def"), "LIBRARY kernel32.dll\nEXPORTS\nExitProcess\nGetCurrentThread\nWaitForSingleObject\n");
    await writeFile(fixture("msvcrt.def"), "LIBRARY msvcrt.dll\nEXPORTS\n_cputs\n");
    await writeFile(fixture("guest.c"), [
      "__declspec(dllimport) void ExitProcess(unsigned);",
      "__declspec(dllimport) void *GetCurrentThread(void);",
      "__declspec(dllimport) unsigned WaitForSingleObject(void *, unsigned);",
      "__declspec(dllimport) int _cputs(const char *);",
      "void entry(void) {",
      "#if WAIT_TIME",
      '  _cputs("stale probe ready");',
      "  WaitForSingleObject(GetCurrentThread(), WAIT_TIME);",
      "#endif",
      "  ExitProcess(TEST_CODE);",
      "}",
    ].join("\n"));
    const build = (args) => execFileSync(zig, args, { cwd: scratch, stdio: "inherit", windowsHide: true });
    build(["dlltool", "-m", "i386:x86-64", "-d", "kernel32.def", "-l", "kernel32.lib"]);
    build(["dlltool", "-m", "i386:x86-64", "-d", "msvcrt.def", "-l", "msvcrt.lib"]);
    for (const [name, code, delay] of [["success", 0, 0], ["failure", 37, 0], ["slow", 73, 2500]]) {
      build(["cc", "-target", "x86_64-windows-gnu", "-Os", "-ffreestanding", "-fno-stack-protector",
        "-DTEST_CODE=" + code, "-DWAIT_TIME=" + delay, "-c", "guest.c", "-o", "guest.obj"]);
      build(["lld-link", "/machine:x64", "/subsystem:console", "/nodefaultlib", "/fixed",
        "/entry:entry", "/timestamp:0", "guest.obj", "kernel32.lib", "msvcrt.lib", "/out:" + name + ".exe"]);
    }
    await writeFile(fixture("malformed.exe"), "Test text, not a PE image.");
  }
  for (const key of Object.keys(process.env))
    if (key.startsWith("EXECUTE_WINDOWS_")) delete process.env[key];
  process.env.EXECUTE_WINDOWS_EXE = target ?? missing;
  if (terminalUI) {
    const cmd = [join(process.env.windir, "System32", "cmd.exe"), "/d", "/k"];
    process.env.EXECUTE_WINDOWS_ARGS = JSON.stringify(terminalPowerShell ? [] : [
      "-w", "new", "new-tab", ...cmd, terminalPanes ? "echo 72" : "echo 42",
      ...(terminalPanes ? [";", "split-pane", "-V", ...cmd, "echo 42"] : []),
    ]);
  }
  if (probe && process.env.EXECUTE_TEST_GUEST_ARGS)
    process.env.EXECUTE_WINDOWS_ARGS = process.env.EXECUTE_TEST_GUEST_ARGS;
  process.env.EXECUTE_WINDOWS_WRITE_ROOT = scratch;
  if (terminalUI) process.env.EXECUTE_WINDOWS_PRIVATE_ROAMING = "1";
  let publicDir = process.env.EXECUTE_TEST_PUBLIC_DIR && resolve(process.env.EXECUTE_TEST_PUBLIC_DIR);
  if (startup?.detailed) {
    await instrumentWorkers(publicDir ?? resolve(root, hostConfig.publicDir ?? "public"), fixture("profile"));
    publicDir = fixture("profile");
  }
  server = await createServer({
    root,
    ...hostConfig,
    configFile: false,
    ...(publicDir ? { publicDir } : {}),
    mode: "windows-host",
    cacheDir: join(root, "build", "windows-host-test-vite"),
    optimizeDeps: { entries: ["dev/windows-host.html"] },
    resolve: { alias: [
      { find: /^@disjukr\/execute$/, replacement: join(root, "lib", "browser", "index.tsx") },
      { find: /^@disjukr\/execute\/style\.css$/, replacement: join(root, "lib", "browser", "style.css") },
    ] },
    server: { ...hostConfig.server, port: 0, watch: null, hmr: false },
  });
  let url;
  const prefix = "Windows host test: ";
  console.log = (line, ...args) => {
    if (typeof line === "string" && line.startsWith(prefix)) url = line.slice(prefix.length);
    else originalLog(line, ...args);
  };
  // Watch the actual asset and host requests, including explicit System32
  // paths. The normal Windows host must never supply the package text engine.
  const dcProbe = process.env.EXECUTE_TEST_D3D11_PREVIEW === "dc";
  const verifyDwrite = graphicsUI || dcProbe || process.env.EXECUTE_TEST_D3D11_PREVIEW === "text";
  let bundledText = false;
  const bundledOnly = new Set(["dwrite.dll"]);
  if (dcProbe || terminalUI) bundledOnly.add("d2d1.dll");
  if (graphicsUI) {
    bundledOnly.add("uxtheme.dll");
    bundledOnly.add("wintypes.dll");
    if (terminalUI || process.env.EXECUTE_TEST_WEBGPU) bundledOnly.add("dcomp.dll");
  }
  const systemReads = [];
  if (verifyDwrite) {
    server.httpServer.on("request", request => {
      const target = new URL(request.url, "http://localhost");
      if (target.pathname.endsWith("/directwrite/dwrite.dll")) bundledText = true;
      if (target.pathname.endsWith("/__execute_windows_host/read")) {
        const path = target.searchParams.get("path") ?? "";
        if (bundledOnly.has(path.split(/[\\/]/).at(-1).toLowerCase())) systemReads.push(path);
      }
    });
  }
  await server.listen();
  console.log = originalLog;
  assert.ok(url, "Vite should announce its authenticated development URL");
  if (!target) {
    const host = new URL(url);
    const metadataURL = new URL("/__execute_windows_host/stat", host.origin);
    metadataURL.searchParams.set("path", fixture("success.exe"));
    const reply = await fetch(metadataURL, {method: "POST",
      headers: {origin: host.origin, authorization: "Bearer " + host.hash.slice(1)}});
    assert.equal(reply.status, 200);
    const metadata = await reply.json(), native = await stat(fixture("success.exe"), {bigint: true});
    assert.equal(metadata.size, Number(native.size));
    assert.equal(BigInt(metadata.lastWriteTime), (native.mtimeNs + 11644473600000000000n) / 100n);
    const directoryURL = new URL("/__execute_windows_host/mkdir", host.origin);
    directoryURL.searchParams.set("path", fixture("new directory"));
    for (const expected of ["created", "exists"]) {
      const reply = await fetch(directoryURL, {method: "POST",
        headers: {origin: host.origin, authorization: "Bearer " + host.hash.slice(1)}});
      assert.equal(await reply.json(), expected);
    }
    assert.ok((await stat(fixture("new directory"))).isDirectory());
    const volumeURL = new URL("/__execute_windows_host/disk-space", host.origin);
    volumeURL.searchParams.set("path", scratch);
    const volume = await (await fetch(volumeURL, {method: "POST",
      headers: {origin: host.origin, authorization: "Bearer " + host.hash.slice(1)}})).json();
    const nativeVolume = await statfs(scratch, {bigint: true});
    assert.equal(BigInt(volume.total), nativeVolume.blocks * nativeVolume.bsize);
    assert.ok(BigInt(volume.available) <= BigInt(volume.free));
  }
  if (terminalUI || (graphicsUI && process.env.EXECUTE_TEST_WEBGPU)) {
    const check = new URL(url);
    check.searchParams.set("denyWarp", "1");
    url = check.href;
  }
  // Exercise the registered Apps path with both command-line and default
  // startup. The interaction tests retain native package metadata coverage.
  const registeredTerminal = terminalUI && !terminalPanes && !terminalMenu && !terminalTabs;
  if (directCalculator || registeredTerminal) {
    const direct = new URL(url);
    direct.searchParams.set("registeredPaths", "1");
    if (registeredTerminal) direct.searchParams.set("packageStores", "1");
    url = direct.href;
  }
  if (process.env.EXECUTE_TEST_D3D11_PREVIEW) {
    const preview = new URL(url);
    preview.searchParams.set("d3d11Preview", "1");
    url = preview.href;
  }
  const runtime = await fetch(new URL("/execute-runtime/process.wasm", url));
  assert.equal(runtime.headers.get("content-type"), "application/wasm", "Build the runtime before testing");
  await runtime.body?.cancel();
  chrome = spawn(chromePath, ["--headless=new", ...(terminalUI ? ["--window-size=1280,880"] : calculatorUI || packagedNotepad ? ["--window-size=1024,880"] : []),
    "--disable-extensions", "--disable-sync",
    "--no-first-run", "--no-default-browser-check", "--remote-debugging-port=0",
    "--user-data-dir=" + fixture("chrome"), "about:blank"], { windowsHide: true, stdio: "ignore" });
  const active = await poll("Chrome DevTools", () => readFile(fixture("chrome/DevToolsActivePort"), "utf8").catch(() => ""));
  const [port] = active.split(/\r?\n/);
  const tabs = await (await fetch("http://127.0.0.1:" + port + "/json/list")).json();
  ws = new WebSocket(tabs.find(tab => tab.type === "page").webSocketDebuggerUrl);
  await new Promise((ok, fail) => { ws.onopen = ok; ws.onerror = fail; });
  let next = 0;
  const calls = new Map();
  const exceptions = [];
  const displays = [];
  const observeWorkers = { autoAttach: true, waitForDebuggerOnStart: false, flatten: true,
    filter: [{ type: "worker" }, { exclude: true }] };
  ws.onmessage = ({ data }) => {
    const msg = JSON.parse(data);
    if ((notepad || calculatorModel || startup?.detailed || debugCalculator) && msg.method === "Target.attachedToTarget") {
      // Guest threads live in nested workers. Collect existing WinRT errors
      // without pausing execution or changing the runtime being tested.
      const { sessionId } = msg.params;
      void startup?.attach(call, sessionId, msg.sessionId ? "guest" : "broker");
      for (const [method, params] of [["Runtime.enable", {}], ["Target.setAutoAttach", observeWorkers]])
        ws.send(JSON.stringify({ id: ++next, sessionId, method, params }));
    }
    if ((notepad || calculatorModel || startup?.detailed || debugCalculator) && msg.sessionId && msg.method === "Runtime.consoleAPICalled") {
      startup?.record(msg);
      const [prefix, line] = msg.params.args;
      if (calculatorModel && prefix?.value === "[Win32 debug]" && line?.value?.startsWith?.("Calculator display "))
        displays.push(line.value.slice("Calculator display ".length));
      if (prefix?.value === "[Win32 debug]" && typeof line?.value === "string" &&
          (process.env.EXECUTE_TEST_WIN32_DEBUG === "1" || /^WinRT (?:fail-fast|stowed) HRESULT /.test(line.value)))
        console.error(line.value.slice(0, 512));
    }
    if (msg.method === "Runtime.exceptionThrown") exceptions.push(msg.params.exceptionDetails.text);
    const listeners = calls.get(msg.id);
    if (!listeners) return;
    calls.delete(msg.id);
    if (msg.error) listeners[1](Error(msg.error.message));
    else listeners[0](msg.result);
  };
  const call = (method, params = {}, sessionId) => new Promise((ok, fail) => {
    const id = ++next;
    calls.set(id, [ok, fail]);
    ws.send(JSON.stringify({ id, method, params, sessionId }));
  });
  const evaluate = async expression => {
    const value = await call("Runtime.evaluate", { expression, returnByValue: true });
    if (value.exceptionDetails) throw Error(value.exceptionDetails.exception?.description ?? value.exceptionDetails.text);
    return value.result.value;
  };
  const copy = (selector) => evaluate('document.querySelector(' + JSON.stringify(selector) + ')?.textContent ?? ""');
  const expectText = (selector, expected) => poll(expected, async () => await copy(selector) === expected);
  async function run(path) {
    await evaluate('(() => { const input = document.querySelector("input"); input.focus(); input.select(); })()');
    await call("Input.insertText", { text: path });
    const point = await evaluate('(() => { const r = document.querySelector("button").getBoundingClientRect(); return { x: r.x + r.width / 2, y: r.y + r.height / 2 }; })()');
    for (const type of ["mousePressed", "mouseReleased"])
      await call("Input.dispatchMouseEvent", { type, button: "left", clickCount: 1, ...point });
  }
  await call("Runtime.enable");
  if (startup) {
    const output = process.env.EXECUTE_TEST_STARTUP_OUTPUT ||
      join(root, "build", terminalUI ? "terminal-startup.json" : calculatorUI ? "calculator-startup.json" : "notepad-startup.json");
    saveStartup = () => startup.save(call, evaluate, output);
    await startup.attach(call, undefined, "page");
  }
  const gpuNotepad = notepad && isPackagedNotepad(notepad) && process.env.EXECUTE_TEST_WEBGPU;
  if (calculatorHandoff || gpuNotepad || terminalUI) {
    if (calculatorModel || debugCalculator || (calculatorUI || terminalUI) && startup?.detailed) await call("Target.setAutoAttach", observeWorkers);
    // The D3D11 device can be requested before package activation is observed.
    if (terminalUI || gpuNotepad || (calculatorUI && process.env.EXECUTE_TEST_WEBGPU)) {
      await call("Page.enable");
      await call("Page.addScriptToEvaluateOnNewDocument", { source: `(() => {
        const stats = window.framesGPU = { errors: [], readbacks: 0, uploads: 0, maskBytes: 0, masks: 0 };
        const owners = new WeakMap();
        const request = GPUAdapter.prototype.requestDevice;
        GPUAdapter.prototype.requestDevice = async function(...args) {
          const device = await request.apply(this, args);
          owners.set(device.queue, device);
          device.addEventListener("uncapturederror", e => stats.errors.push(e.error.message));
          return device;
        };
        // Keep instrumentation in the test page. Queue completion includes
        // prior work and browser scheduling, not just shader execution.
        const create = GPUDevice.prototype.createCommandEncoder;
        let start;
        GPUDevice.prototype.createCommandEncoder = function(...args) {
          start = performance.now();
          return create.apply(this, args);
        };
        const submit = GPUQueue.prototype.submit;
        GPUQueue.prototype.submit = function(buffers) {
          const label = buffers[0]?.label;
          if (label === "Execute acrylic") window.compositionDevice = owners.get(this);
          stats[label] = (stats[label] || 0) + 1;
          submit.call(this, buffers);
          if (label === "Execute acrylic" || label === "Execute composition") {
            const now = performance.now();
            const key = label + " timing";
            const times = stats[key] ??= { encodeMs: 0, queueMs: 0, completed: 0 };
            times.encodeMs += now - start;
            this.onSubmittedWorkDone().then(() => {
              times.queueMs += performance.now() - now;
              times.completed++;
            }, () => {});
          }
        };
        const read = GPUCommandEncoder.prototype.copyTextureToBuffer;
        GPUCommandEncoder.prototype.copyTextureToBuffer = function(...args) {
          stats.readbacks++;
          return read.apply(this, args);
        };
        const external = GPUQueue.prototype.copyExternalImageToTexture;
        stats.externalCopies = 0;
        stats.externalPixels = 0;
        GPUQueue.prototype.copyExternalImageToTexture = function(src, dst, extent) {
          stats.externalCopies++;
          stats.externalPixels += (extent.width ?? extent[0]) * (extent.height ?? extent[1]);
          return external.call(this, src, dst, extent);
        };
        const write = GPUQueue.prototype.writeTexture;
        GPUQueue.prototype.writeTexture = function(dst, data, ...args) {
          stats.uploads += data.byteLength;
          if (dst.texture.format === "r8unorm") {
            stats.maskBytes += data.byteLength;
            stats.masks++;
          }
          return write.call(this, dst, data, ...args);
        };
      })()` });
    }
  }
  if (terminalUI) {
    const { checkTerminal } = await import("./windows-terminal-ui.mjs");
    await checkTerminal({ call, evaluate, poll, guestTimeoutMs, url, startup, powerShell: terminalPowerShell,
      tabs: terminalTabs, menu: terminalMenu, panes: terminalPanes });
    if (terminalPowerShell || terminalMenu) {
      const roots = (await readdir(scratch)).filter(name => name.startsWith("roaming-"));
      assert.equal(roots.length, 1);
      const history = await readFile(join(scratch, roots[0], "Microsoft", "Windows",
        "PowerShell", "PSReadLine", "ConsoleHost_history.txt"), "utf8");
      const commands = history.replace(/^\uFEFF/, "").split(/\r?\n/);
      const expected = terminalMenu ? ["8*9", "72"] :
        ["6*7", "cmd /d /c echo 42", ...(terminalTabs ? ["8*9", "9*9"] : [])];
      for (const command of expected)
        assert.ok(commands.includes(command), "Missing PSReadLine history entry for " + command);
    }
    assert.deepEqual(exceptions, []);
  } else if (calculatorHandoff || protocolHandoff) {
    startup?.mark("start");
    await call("Page.navigate", { url });
    const family = await poll("package activation", async () =>
      await evaluate("document.querySelector('main')?.dataset.guestPackage") ||
      await copy("header [role=alert]") || await copy("header [role=status]"), guestTimeoutMs);
    startup?.mark("package");
    assert.equal(family, protocolHandoff ? process.argv[4] : "Microsoft.WindowsCalculator_8wekyb3d8bbwe");
    if (calculatorUI) {
      if (process.env.EXECUTE_TEST_WEBGPU) assert.ok(await evaluate("!!window.framesGPU"), "WebGPU instrumentation loaded");
      const { checkCalculator } = await import("./windows-calculator-ui.mjs");
      await checkCalculator({ call, evaluate, poll, guestTimeoutMs, startup });
      if (process.env.EXECUTE_TEST_WEBGPU) {
        const frames = await evaluate("window.framesGPU");
        console.log("WebGPU frames", frames);
        assert.deepEqual(frames.errors, []);
        assert.equal(await evaluate("document.documentElement.dataset.warpRequested || null"), null);
        assert.ok(frames["Execute glyph mask"], "Direct2D glyphs reached the browser device");
        assert.equal(frames.readbacks, 0);
        assert.ok(frames.masks > 0, "WinUI coverage masks reached WebGPU");
        assert.ok(frames["Execute composition"] && frames["Execute acrylic"]);
      }
    }
    if (calculatorModel) {
      const outcome = await poll("calculator model display values", async () =>
        displays.length >= 10 || await copy("header [role=alert]") || await copy("header [role=status]"), guestTimeoutMs);
      assert.equal(outcome,true);
      assert.deepEqual(displays,["0","6","6","7","42","0","2","2","3","5"]);
      console.log("Guest calculator model passed", { displays });
    }
    assert.deepEqual(exceptions, []);
    console.log(directCalculator ? "Direct package launch passed" : "Guest package handoff passed", { family });
  } else if (probe) {
    if (process.env.EXECUTE_TEST_D3D11_PREVIEW) {
      await call("Page.enable");
      await call("Page.addScriptToEvaluateOnNewDocument", { source: `
        window.d3dCommands = [];
        const submit = GPUQueue.prototype.submit;
        GPUQueue.prototype.submit = function(buffers) {
          for (const buffer of buffers) if (buffer.label) window.d3dCommands.push(buffer.label);
          return submit.call(this, buffers);
        };
      ` });
    }
    await call("Page.navigate", { url });
    if (process.env.EXECUTE_TEST_D3D11_PREVIEW === "composition") {
      await poll("D3D11 frozen GPU surface", () => evaluate(`(() => {
        if (!window.d3dCommands?.includes("Execute DXGI composition")) return false;
        const canvas = document.querySelector(".execute-window canvas");
        if (!canvas || canvas.width < 81 || canvas.height < 57) return false;
        const {data} = canvas.getContext("2d").getImageData(0,0,81,57);
        for (let y=0;y<57;y++) for (let x=0;x<81;x++) {
          const i=4*(y*81+x);
          const magenta=data[i]===255 && !data[i+1] && data[i+2]===255 && data[i+3]===255;
          if (magenta !== (x>=16 && x<80 && y>=8 && y<56)) return false;
        }
        return true;
      })()`), guestTimeoutMs);
    }
    if (process.argv[5] === "--check-composition-scene") {
      await poll("translated DirectComposition sprite", () => evaluate(`(() => {
        const canvas = [...document.querySelectorAll("canvas")].find(c => c.width===160 && c.height===120);
        if (!canvas) return false;
        const {data} = canvas.getContext("2d").getImageData(0,0,160,120);
        for (let y=0;y<120;y++) for (let x=0;x<160;x++) {
          const i=4*(y*160+x);
          const magenta=data[i]===255 && !data[i+1] && data[i+2]===255 && data[i+3]===255;
          if (magenta !== (x>=16 && x<80 && y>=8 && y<40)) return false;
        }
        return true;
      })()`), guestTimeoutMs);
    }
    const screenshot = process.env.EXECUTE_TEST_GUEST_SCREENSHOT;
    let nextCapture = Date.now()+3000;
    const outcome = await poll("guest probe exit", async () => {
      const result = await copy("header [role=alert]") || await copy("header [role=status]");
      if (!result && screenshot && Date.now()>=nextCapture) {
        const frame = await call("Page.captureScreenshot", {format: "png"});
        await writeFile(screenshot, Buffer.from(frame.data, "base64"));
        nextCapture=Date.now()+3000;
      }
      return result;
    }, guestTimeoutMs);
    assert.equal(outcome, "Guest exited with code " + expectedCode + ".", target + " — " + outcome);
    assert.deepEqual(exceptions, []);
    if (process.env.EXECUTE_TEST_D3D11_PREVIEW) {
      const commands = await evaluate("window.d3dCommands");
      console.log("D3D11 submissions", commands);
      // An HDC is cleared via GDI. Its Direct2D coverage masks still go
      // through the accelerated tile path, one submission per stroke.
      if (dcProbe) assert.ok(commands.filter(command => command === "Execute glyph mask").length >= 5);
      else assert.ok(commands.includes("Execute D3D11 Clear"));
      if (process.env.EXECUTE_TEST_D3D11_PREVIEW === "text") {
        assert.ok(commands.includes("Execute D2D fill"));
        assert.ok(commands.includes("Execute D2D bitmap"));
        assert.ok(commands.includes("Execute glyph mask"));
      }
      if (process.env.EXECUTE_TEST_D3D11_PREVIEW === "draw") assert.ok(commands.includes("Execute D3D11 Draw"));
    }
    console.log("Windows host probe passed", { target, expectedCode });
  } else if (!notepad) {
    await call("Page.navigate", { url });
    await expectText("[role=alert]", "Windows host launch: Not found");
    await run(fixture("success.exe"));
    await expectText("[role=status]", "Guest exited with code 0.");
    assert.equal(await copy("[role=alert]"), "", "Exit zero is not a launch error");
    assert.equal(await copy("[data-testid=guest-output]"), "");
    assert.equal(await evaluate('document.querySelectorAll("canvas").length'), 0);
    await run(fixture("failure.exe"));
    await expectText("[role=alert]", "Guest exited with code 37.");
    assert.equal(await copy("[role=status]"), "", "Previous run status is cleared");
    assert.equal(await copy("[data-testid=guest-output]"), "");
    assert.equal(await evaluate('document.querySelectorAll("canvas").length'), 0);
    await run(fixture("malformed.exe"));
    await expectText("[role=alert]", "Error: Missing DOS header");
    assert.equal(await copy("[role=status]"), "", "Thrown errors do not report normal exit");
    await run(fixture("slow.exe"));
    await poll("old guest begins waiting", async () => (await copy("[data-testid=guest-output]")).includes("stale probe ready"));
    await run(missing);
    await expectText("[role=alert]", "Windows host launch: Not found");
    // The earlier desktop remains mounted when prepare fails. Let its guest reach ExitProcess.
    await sleep(3500);
    assert.equal(await copy("[role=alert]"), "Windows host launch: Not found");
    assert.equal(await evaluate('document.querySelectorAll("[role=alert], [role=status]").length'), 1);
    assert.deepEqual(exceptions, []);
    console.log("Windows host exit test passed: 0/nonzero outcomes, startup exception, and stale run.");
  } else {
    await call("Target.setAutoAttach", observeWorkers);
    await checkNotepad(notepad, { call, evaluate, url, startup, poll: (label, callback) => poll(label, callback, guestTimeoutMs) });
    if (gpuNotepad) {
      const frames = await evaluate("window.framesGPU");
      console.log("Notepad WebGPU frames", frames);
      assert.deepEqual(frames.errors, []);
      assert.ok(frames["Execute glyph mask"] && frames.readbacks, "RichEdit glyphs reached WebGPU and returned to GDI");
    }
    assert.deepEqual(exceptions, []);
  }
  if (verifyDwrite) {
    assert.ok(bundledText, "Expected the bundled Wine DirectWrite asset");
    assert.deepEqual(systemReads, [], "Guest requested a host copy of a bundled DLL");
    console.log("Verified zero host reads for " + [...bundledOnly].join(", "));
  }
  const finish = saveStartup;
  saveStartup = undefined;
  await finish?.();
} catch (error) {
  // Preserve the startup trace even if an interaction times out afterwards.
  await saveStartup?.().catch(failure => console.error("Could not save startup trace", failure));
  throw error;
} finally {
  console.log = originalLog;
  if (ws?.readyState === WebSocket.OPEN)
    ws.send(JSON.stringify({ id: 1000000, method: "Browser.close" }));
  if (chrome?.exitCode === null) {
    await Promise.race([new Promise(resolve => chrome.once("exit", resolve)), sleep(1500)]);
    if (chrome.exitCode === null) chrome.kill();
  }
  ws?.close();
  await server?.close();
  await rm(scratch, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 });
}

async function poll(label, callback, timeoutMs = defaultTimeoutMs) {
  const controller = new AbortController();
  const { signal } = controller;
  async function check() {
    while (!signal.aborted) {
      const result = await callback();
      if (result) return result;
      await sleep(250, undefined, { signal });
    }
  }
  const deadline = sleep(timeoutMs, undefined, { signal }).then(() => {
    throw Error(`Timed out after ${timeoutMs} ms waiting for ${label}`);
  });
  try {
    return await Promise.race([check(), deadline]);
  } finally {
    controller.abort();
  }
}
