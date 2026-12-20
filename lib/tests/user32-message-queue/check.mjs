/* SPDX-License-Identifier: GPL-2.0-or-later */
import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { once } from "node:events";
import { existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { setTimeout as delay } from "node:timers/promises";
import { runCommand } from "../../build-tools.js";

const [runtime, extra] = process.argv.slice(2);
if (!runtime || extra || !process.env.CHROME)
  throw Error("Usage: CHROME=path/to/chrome node lib/tests/user32-message-queue/check.mjs RUNTIME");

const work = mkdtempSync(join(tmpdir(), "execute-user32-queue-"));
const run = (...args) => runCommand([process.env.ZIG ?? "zig", ...args], work);
let server, chrome, timer, debuggerSocket;
async function typeInGuest() {
  const portFile = join(work, "chrome", "DevToolsActivePort");
  const deadline = Date.now() + 20000;
  async function poll(read) {
    while (Date.now() < deadline) {
      const value = await read();
      if (value) return value;
      await delay(50);
    }
    throw Error("Timed out finding the focused guest window");
  }
  const port = await poll(() => {
    if (!existsSync(portFile)) return undefined;
    try { return readFileSync(portFile, "utf8").split(/\r?\n/)[0]; }
    catch (error) {
      if (!["EBUSY", "ENOENT"].includes(error.code)) throw error;
      return undefined;
    }
  });
  const page = await poll(async () => {
    const targets = await (await fetch("http://127.0.0.1:" + port + "/json/list")).json();
    return targets.find(target => target.type === "page" && target.url.includes(":" + server.address().port + "/"));
  });
  debuggerSocket = new WebSocket(page.webSocketDebuggerUrl);
  await once(debuggerSocket, "open");
  let id = 0;
  function call(method, params) {
    const requestId = ++id;
    return new Promise((resolve, reject) => {
      function receive(event) {
        const message = JSON.parse(event.data);
        if (message.id !== requestId) return;
        debuggerSocket.removeEventListener("message", receive);
        if (message.error) reject(Error(message.error.message));
        else resolve(message.result);
      }
      debuggerSocket.addEventListener("message", receive);
      debuggerSocket.send(JSON.stringify({ id: requestId, method, params }));
    });
  }
  await poll(async () => {
    const response = await call("Runtime.evaluate", {
      expression: `(() => {
        const window = document.querySelector(".execute-window[data-maximized]");
        const canvas = window?.querySelector("canvas");
        if (!canvas || canvas.width < 300) return false;
        canvas.focus();
        return document.activeElement === canvas;
      })()`,
      returnByValue: true,
    });
    return response.result.value;
  });
  for (const type of ["keyDown", "keyUp"])
    await call("Input.dispatchKeyEvent", { type, key: "F2", code: "F2", windowsVirtualKeyCode: 113 });
  const scrollArrow=await poll(async () => {
    const response=await call("Runtime.evaluate",{
      expression:`(() => {
        const bar=document.querySelector('[data-scrollbar="vertical"]');
        const arrow=bar?.querySelector('[data-scroll-action="1"]');
        const box=arrow?.getBoundingClientRect();
        const thumb=bar?.querySelector('.execute-guest-scroll-thumb');
        if (!box || arrow.disabled || !box.width || !box.height ||
            Math.abs(parseFloat(thumb?.style.top) - 5000/121) > 0.01) return false;
        const x=box.left+box.width/2,y=box.top+box.height/2;
        return document.elementFromPoint(x,y)===arrow && {x,y};
      })()`,
      returnByValue:true,
    });
    return response.result.value;
  });
  const resizeRequests=await call("Runtime.evaluate", {
    expression:"window.fixtureBrowserResizes",
    returnByValue:true,
  });
  assert.equal(resizeRequests.result.value,0,"guest placement must not echo a browser resize");
  for (const type of ["mousePressed","mouseReleased"])
    await call("Input.dispatchMouseEvent",{type,...scrollArrow,button:"left",clickCount:1});
  async function systemMenuClick(expression) {
    const point=await poll(async()=>{
      const response=await call("Runtime.evaluate",{
        expression:`(() => {
          const control=${expression};
          const box=control?.getBoundingClientRect();
          if (!box || control.disabled || !box.width || !box.height) return false;
          const x=box.left+box.width/2,y=box.top+box.height/2;
          return document.elementFromPoint(x,y)===control && {x,y};
        })()`,
        returnByValue:true,
      });
      return response.result.value;
    }).catch(error=>{throw Error("System menu click did not resolve: "+expression,{cause:error});});
    for (const type of ["mousePressed","mouseReleased"])
      await call("Input.dispatchMouseEvent",{type,...point,button:"left",clickCount:1});
  }
  await systemMenuClick(`document.querySelector('[data-control="close"]')?.disabled &&
      !document.querySelector('[data-system-command="61456"]') &&
      document.querySelector(".execute-system-menu > summary")`);
  await systemMenuClick(`document.querySelector('[data-system-command="4656"]')`);
  await systemMenuClick(`!document.querySelector('[data-system-command="4656"]') &&
      document.querySelector(".execute-system-menu > summary")`);
  await systemMenuClick(`document.querySelector('[data-system-command="61488"]')`);
  await systemMenuClick(`document.querySelector("[data-maximized] .execute-system-menu > summary")`);
  await systemMenuClick(`document.querySelector('[data-system-command="61728"]')`);
  await systemMenuClick(`!document.querySelector('[data-system-command="4656"]') &&
      !document.querySelector(".execute-window[data-maximized]") &&
      document.querySelector('[data-control="close"]')`);
  const point = await poll(async () => {
    const response = await call("Runtime.evaluate", {
      expression: `(() => {
        const canvas = document.querySelector("canvas");
        if (document.querySelector('[data-scrollbar="vertical"]')?.style.display !== "none") return false;
        if (!canvas || canvas.style.cursor !== "text" || canvas.closest(".execute-window")?.style.left !== "30px" ||
            !canvas.getBoundingClientRect().width) return false;
        if (canvas.getContext("2d").getImageData(1, 1, 1, 1).data.join() !== "36,104,167,255") return false;
        canvas.focus();
        const rect = canvas.getBoundingClientRect();
        return document.activeElement === canvas && {x: Math.floor(rect.left + 10), y: Math.floor(rect.top + 10)};
      })()`,
      returnByValue: true,
    });
    return response.result.value;
  });
  await call("Input.dispatchMouseEvent", { type: "mouseMoved", ...point });
  await poll(async () => {
    const response = await call("Runtime.evaluate", {
      expression: "document.querySelector('canvas')?.style.cursor === 'pointer' && document.querySelector('canvas').getContext('2d').getImageData(9, 1, 1, 1).data.join() === '165,42,95,255'",
      returnByValue: true,
    });
    return response.result.value;
  });
  await call("Input.dispatchMouseEvent", { type: "mouseMoved", x: 0, y: 0 });
  const marker = color => poll(async () => (await call("Runtime.evaluate", {
    expression:`document.querySelector('canvas').getContext('2d').getImageData(9,1,1,1).data.join() === '${color},255'`,
    returnByValue:true,
  })).result.value);
  await marker("55,155,105");
  for (const type of ["mouseMoved","mousePressed","mouseReleased"])
    await call("Input.dispatchMouseEvent", { type, ...point, button:"left", clickCount:1 });
  await marker("77,10,199");
  await call("Input.dispatchMouseEvent", { type:"mouseMoved", x:0, y:0 });
  await marker("17,137,157");
  await call("Input.dispatchMouseEvent", {type:"mouseMoved", ...point});
  await call("Input.dispatchMouseEvent", {type:"mousePressed", ...point, button:"left", buttons:1, clickCount:1});
  const moved = {x:point.x+16,y:point.y+10};
  await call("Input.dispatchMouseEvent", {type:"mouseMoved", ...moved, button:"left", buttons:1});
  await call("Input.dispatchMouseEvent", {type:"mouseReleased", ...moved, button:"left", buttons:0, clickCount:1});
  for (const type of ["keyDown", "keyUp"]) {
    await call("Input.dispatchKeyEvent", { type, key: "a", code: "KeyA", windowsVirtualKeyCode: 65 });
  }
}
try {
  const imports = {
    kernel32: ["GetLastError", "SetLastError", "GetProcessHeap", "GetModuleHandleW", "HeapFree", "HeapValidate", "CreateThread",
      "WaitForSingleObject", "GetExitCodeThread", "CloseHandle", "GetCommandLineW", "CreateProcessW",
      "GetExitCodeProcess", "GlobalAlloc", "GlobalLock", "GlobalUnlock"],
    user32: ["GetKeyState", "GetKeyboardState", "GetKeyboardType", "ToUnicode", "RegisterClassExW", "CreateWindowExW", "DefWindowProcW", "DestroyWindow", "PostMessageW",
      "PeekMessageW", "GetMessageW", "DispatchMessageW", "SetTimer", "SetCoalescableTimer", "KillTimer",
      "GetWindowLongPtrW", "SetWindowLongPtrW",
      "GetSysColor", "GetSysColorBrush", "FillRect", "ShowWindow", "IsIconic", "IsZoomed", "IsWindowVisible",
      "TranslateMessage", "GetFocus", "SetFocus",
      "UpdateWindow", "RedrawWindow", "BeginPaint", "EndPaint", "GetUpdateRect",
      "MoveWindow", "GetWindowRect", "GetClientRect", "ClientToScreen", "SetWindowPos",
      "GetDC", "ReleaseDC",
      "DrawFocusRect",
      "LoadIconW", "LoadImageW", "DestroyIcon",
      "TrackMouseEvent", "GetMessagePos", "GetCapture",
      "LoadCursorW", "SetCursor", "GetCursor", "GetCursorInfo", "DestroyCursor", "ShowCursor",
      "GetThreadDpiAwarenessContext", "GetWindowDpiAwarenessContext", "GetDpiForWindow",
      "SetThreadDpiAwarenessContext",
      "OpenClipboard", "CloseClipboard", "EmptyClipboard", "IsClipboardFormatAvailable",
      "SetClipboardData", "GetClipboardData", "GetClipboardOwner", "GetClipboardSequenceNumber",
      "EnableWindow", "IsWindowEnabled",
      "SetActiveWindow", "GetActiveWindow",
      "SetWindowPlacement", "GetWindowPlacement",
      "SetScrollPos", "GetScrollPos", "SetScrollInfo", "GetScrollInfo",
      "GetSystemMenu", "GetMenuItemID", "RemoveMenu", "EnableMenuItem",
      "CreatePopupMenu", "AppendMenuW", "GetMenu", "GetSubMenu", "SendMessageW",
      "MonitorFromWindow", "GetDpiForSystem", "RegisterWindowMessageW", "LoadAcceleratorsW",
      "CopyAcceleratorTableW", "DestroyAcceleratorTable"],
    gdi32: ["GetObjectType", "DeleteObject", "CreateSolidBrush", "GetTextColor", "SetTextColor",
      "GetROP2", "GetBkMode", "GetCurrentObject",
      "CreateCompatibleDC", "CreateDIBSection",
      "SelectObject", "GetPixel", "DeleteDC"],
    shcore: ["GetDpiForMonitor", "GetScaleFactorForMonitor", "SHStrDupW"],
  };
  for (const [name, symbols] of Object.entries(imports)) {
    writeFileSync(join(work, name + ".def"), `LIBRARY ${name}.dll\nEXPORTS\n${symbols.join("\n")}\n`);
    run("dlltool", "-m", "i386:x86-64", "-d", name + ".def", "-l", name + ".lib");
  }
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
    "-fno-stack-protector", "-Werror", "-c", join(import.meta.dirname, "probe.c"), "-o", "probe.obj");
  run("rc", "/fo", "probe.res", join(import.meta.dirname, "probe.rc"));
  run("rc", "/fo", "icons.res", join(import.meta.dirname, "../fixtures/tray.rc"));
  run("lld-link", "/machine:x64", "/entry:start", "/subsystem:console", "/nodefaultlib",
    "/out:probe.exe", "probe.obj", "probe.res", "icons.res", ...Object.keys(imports).map(name => name + ".lib"));

  const libraries = ["kernelbase.dll", "user32.dll", "gdi32.dll", "shcore.dll", "ucrtbase.dll", "combase.dll"];
  const html = `<!doctype html><style>body { margin: 0; width: 800px; height: 600px }</style>
<script type="module">
import { runProcessGroup } from "/process-group.js";
window.fixtureBrowserResizes = 0;
window.Worker = class extends Worker {
  postMessage(message, ...args) {
    if (message.kind === "resize") ++window.fixtureBrowserResizes;
    return super.postMessage(message, ...args);
  }
};
const baseURL = new URL("/assets/", location.href);
const path = "C:\\\\Fixture\\\\message-probe.exe";
const bytes = async url => new Uint8Array(await (await fetch(url)).arrayBuffer());
let result;
try {
  const module = await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
  const files = { [path]: await bytes("/probe.exe") };
  for (const name of ${JSON.stringify(libraries)})
    files[name] = await bytes("/assets/" + name);
  result = { code: await runProcessGroup(module, files, path, () => {}, { baseURL, display: document.body }) };
} catch (error) {
  result = { error: error.stack ?? String(error) };
}
await fetch("/result", { method: "POST", body: JSON.stringify(result) });
</script>`;
  const routes = new Map([
    ["/", [html, "text/html; charset=utf-8"]],
    ["/probe.exe", [readFileSync(join(work, "probe.exe")), "application/octet-stream"]],
  ]);
  for (const name of ["process-group.js", "openal.js", "stream-stretch.js"])
    routes.set("/" + name, [readFileSync(join(import.meta.dirname, "../../browser", name)), "text/javascript"]);
  for (const name of [
    "process.wasm", "process-server.wasm", "process-services.js", "process-worker.js",
    "server-worker.js", "threads.js", "run.js", "api-set-schema.js", "pe.js",
    ...libraries,
  ]) {
    const type = name.endsWith(".wasm") ? "application/wasm" :
      name.endsWith(".js") ? "text/javascript" : "application/octet-stream";
    routes.set("/assets/" + name, [readFileSync(join(runtime, "assets", name)), type]);
  }
  const result = new Promise((resolve, reject) => {
    server = createServer(async (request, response) => {
      if (request.method === "POST" && request.url === "/result") {
        try {
          const chunks = [];
          for await (const chunk of request) chunks.push(chunk);
          const data = JSON.parse(Buffer.concat(chunks).toString());
          response.writeHead(204).end();
          resolve(data);
        } catch (error) {
          response.writeHead(400).end();
          reject(error);
        }
        return;
      }
      const route = routes.get(request.url);
      if (!route) return response.writeHead(404).end();
      response.writeHead(200, {
        "Content-Type": route[1],
        "Cross-Origin-Opener-Policy": "same-origin",
        "Cross-Origin-Embedder-Policy": "require-corp",
      }).end(route[0]);
    });
    server.once("error", reject);
    timer = setTimeout(() => reject(Error("Timed out waiting for the User32 guest")), 30000);
    server.listen(0, "127.0.0.1", () => {
      chrome = spawn(process.env.CHROME, [
        "--headless", "--disable-background-networking", "--no-first-run",
        "--remote-debugging-port=0",
        "--user-data-dir=" + join(work, "chrome"),
        "http://127.0.0.1:" + server.address().port + "/",
      ], { stdio: "ignore" });
      chrome.once("error", reject);
      chrome.once("exit", (code, signal) => reject(Error(`Chrome exited before reporting the guest result (${code ?? signal})`)));
      void typeInGuest().catch(reject);
    });
  });
  assert.deepEqual(await result, { code: 42 });
  console.log("Guest passed User32 message timers, browser typing and mouse tracking, drawing and DC lifetime, placement, menus, icons, DPI, immediate and delayed cross-process Unicode clipboard.");
} finally {
  clearTimeout(timer);
  debuggerSocket?.close();
  if (chrome && chrome.exitCode === null && chrome.signalCode === null) {
    const closed = once(chrome, "close");
    chrome.kill();
    await closed;
  }
  if (server?.listening) await new Promise(resolve => server.close(resolve));
  rmSync(work, { recursive: true, force: true, maxRetries: 4, retryDelay: 100 });
}
