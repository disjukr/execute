import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { once } from "node:events";
import { existsSync, mkdtempSync, readFileSync, rmSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { extname, join } from "node:path";
import { setTimeout as delay } from "node:timers/promises";

const [, , runtime, fixture, mode = "W"] = process.argv;
assert.ok(runtime && fixture && ["W", "D", "R"].includes(mode));
const files = new Map([
  ["/test/index.html", join(import.meta.dirname, "index.html")],
  ["/test/heap-compact-probe.exe", fixture],
  ["/process-group.js", join(import.meta.dirname, "../../browser/process-group.js")],
]);
for (const name of ["process.wasm", "process-server.wasm", "process-worker.js", "server-worker.js",
  "run.js", "process-services.js", "api-set-schema.js", "pe.js", "threads.js",
  "shell-watch-broker.js", "kernelbase.dll"])
  files.set("/assets/" + name, join(runtime, "assets", name));

const server = createServer((request, response) => {
  const file = files.get(new URL(request.url, "http://localhost").pathname);
  if (!file) return response.writeHead(404).end();
  response.writeHead(200, {
    "Content-Type": ({".html": "text/html", ".js": "text/javascript", ".wasm": "application/wasm"})[extname(file)] ??
      "application/octet-stream",
    "Cross-Origin-Opener-Policy": "same-origin",
    "Cross-Origin-Embedder-Policy": "require-corp",
    "Cache-Control": "no-store",
  }).end(readFileSync(file));
});
const profile = mkdtempSync(join(tmpdir(), "execute-heap-compact-chrome-"));
let chrome, socket, launchError;
async function wait(probe) {
  for (let attempt = 0; attempt < 450; attempt++) {
    if (launchError) throw launchError;
    const value = await probe();
    if (value) return value;
    await delay(100);
  }
  throw Error("Timed out waiting for the guest HeapCompact");
}
try {
  server.listen(0, "127.0.0.1");
  await once(server, "listening");
  chrome = spawn(process.env.CHROME || "google-chrome", [
    "--headless", "--disable-background-networking", "--remote-debugging-port=0",
    "--user-data-dir=" + profile, "http://127.0.0.1:" + server.address().port + "/test/index.html?mode=" + mode,
  ], {stdio: "ignore"});
  chrome.on("error", error => { launchError = error; });
  const active = join(profile, "DevToolsActivePort");
  const port = await wait(() => existsSync(active) && readFileSync(active, "utf8").split("\n")[0]);
  const pages = await (await fetch("http://127.0.0.1:" + port + "/json")).json();
  socket = new WebSocket(pages.find(page => page.type === "page").webSocketDebuggerUrl);
  await once(socket, "open");
  const pending = new Map();
  let serial = 0;
  socket.onmessage = ({data}) => {
    const message = JSON.parse(data);
    pending.get(message.id)?.(message.result);
    pending.delete(message.id);
  };
  const result = await wait(async () => {
    const id = ++serial;
    const request = new Promise(ok => pending.set(id, ok));
    socket.send(JSON.stringify({id, method: "Runtime.evaluate", params: {
      expression: 'document.querySelector("#result")?.textContent', returnByValue: true,
    }}));
    const value = (await request)?.result?.value;
    return value && value !== "Running" && value;
  });
  if (mode === "R") assert.match(result, /Missing export HeapCompact/);
  else assert.equal(result, "42");
  console.log(`Chromium actual AMD64 worker heap snapshot ${mode}: ${result}`);
} finally {
  socket?.close();
  if (chrome?.pid && chrome.exitCode === null && chrome.signalCode === null) {
    const closed = once(chrome, "close");
    chrome.kill();
    await closed;
  }
  if (server.listening) await new Promise(ok => server.close(ok));
  rmSync(profile, {recursive: true, force: true, maxRetries: 4, retryDelay: 100});
}
