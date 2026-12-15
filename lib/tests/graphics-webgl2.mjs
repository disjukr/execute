// Run directly against checked-out sources: CHROME=/path/to/chromium node lib/tests/graphics-webgl2.mjs
import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { once } from "node:events";
import { existsSync, mkdtempSync, readFileSync, rmSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { setTimeout as sleep } from "node:timers/promises";

const route = new Map([
  ["/", ["tests/graphics/webgl2-textures.html", "text/html"]],
  ["/tests/graphics/webgl2-textures.html", ["tests/graphics/webgl2-textures.html", "text/html"]],
  ["/tests/graphics/webgl2-textures-worker.js", ["tests/graphics/webgl2-textures-worker.js", "text/javascript"]],
  ["/browser/graphics/webgl2-fixed.js", ["browser/graphics/webgl2-fixed.js", "text/javascript"]],
  ["/browser/graphics/webgl2-textures.js", ["browser/graphics/webgl2-textures.js", "text/javascript"]],
  ["/browser/graphics/contract.js", ["browser/graphics/contract.js", "text/javascript"]],
]);
const server = createServer((request, reply) => {
  const file = route.get(new URL(request.url, "http://localhost").pathname);
  if (!file) return reply.writeHead(404).end();
  try {
    const bytes = readFileSync(join(import.meta.dirname, "..", file[0]));
    reply.writeHead(200, {"Content-Type": file[1]}).end(bytes);
  } catch (error) { reply.writeHead(500).end(String(error)); }
});
await new Promise((resolve) => server.listen(0, "127.0.0.1", resolve));
const profile = mkdtempSync(join(tmpdir(), "execute-webgl2-"));
const browser = spawn(process.env.CHROME || (process.platform === "darwin"
  ? "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"
  : "google-chrome"), [
  "--headless=new", "--window-size=800,600", "--force-device-scale-factor=1",
  "--remote-debugging-port=0", "--no-first-run", "--user-data-dir=" + profile,
  "--enable-unsafe-swiftshader", "--use-angle=swiftshader",
  "--disable-features=WebGPU", "about:blank",
], {stdio: "ignore"});
let launchError;
browser.on("error", (error) => { launchError = error; });
let socket;
async function until(check) {
  for (let retry = 0; retry < 150; retry++) {
    if (launchError) throw launchError;
    if (browser.exitCode !== null) throw new Error("Chromium exited: " + browser.exitCode);
    const result = await check();
    if (result) return result;
    await sleep(100);
  }
  throw new Error("Timed out waiting for WebGL2 worker / browser");
}
try {
  const devTools = join(profile, "DevToolsActivePort");
  await until(() => existsSync(devTools));
  const port = readFileSync(devTools, "utf8").split("\n")[0];
  const pages = await (await fetch("http://127.0.0.1:" + port + "/json")).json();
  socket = new WebSocket(pages.find((entry) => entry.type === "page").webSocketDebuggerUrl);
  await new Promise((resolve, reject) => {
    socket.onopen = resolve;
    socket.onerror = reject;
  });
  const pending = new Map();
  let id = 0;
  socket.onmessage = ({data}) => {
    const reply = JSON.parse(data);
    const settle = pending.get(reply.id);
    if (settle) {
      pending.delete(reply.id);
      settle(reply);
    }
  };
  async function call(method, params = {}) {
    const seq = ++id;
    const promise = new Promise((resolve) => pending.set(seq, resolve));
    socket.send(JSON.stringify({id: seq, method, params}));
    const reply = await promise;
    if (reply.error) throw new Error(reply.error.message);
    return reply.result;
  }
  async function evaluate(expression) {
    const reply = await call("Runtime.evaluate", {expression, awaitPromise: true, returnByValue: true});
    if (reply.exceptionDetails) throw new Error(reply.exceptionDetails.exception?.description);
    return reply.result.value;
  }

  await call("Page.navigate", {
    url: "http://127.0.0.1:" + server.address().port + "/tests/graphics/webgl2-textures.html",
  });
  const result = await until(() => evaluate("window.gpuFixture ?? null"));
  assert.ok(!result.error, result.error);
  assert.equal(result.finishes, 0);
  assert.equal(result.blits, 2);
  assert.equal(result.reads, 3);
  assert.ok(result.waits >= 1);
  // Observe the page's actual composited, worker-presented canvas. Read
  // back the screenshot in the fixture, not the renderer's normal path.
  const {data} = await call("Page.captureScreenshot", {format: "png", captureBeyondViewport: false});
  const pixels = await evaluate(`(async () => {
    const bitmap = await createImageBitmap(await (await fetch("data:image/png;base64,${data}")).blob());
    const image = new OffscreenCanvas(bitmap.width, bitmap.height).getContext("2d");
    image.drawImage(bitmap, 0, 0);
    return [[8,8],[48,8],[8,48],[48,48]].map(([x,y]) => Array.from(image.getImageData(x,y,1,1).data));
  })()`);
  assert.deepEqual(pixels, result.colors);
  console.log("Worker WebGL2 real GPU copy, fence, loss, and composited top-left pixels passed");
} finally {
  socket?.close();
  if (browser.pid && browser.exitCode === null) {
    const exited = once(browser, "exit");
    browser.kill();
    await Promise.race([exited, sleep(3000)]);
    if (browser.exitCode === null) browser.kill("SIGKILL");
  }
  server.close();
  rmSync(profile, {recursive: true, force: true});
}
