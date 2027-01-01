// Share the same isolated loopback fixture server and disposable browser
// profile between the desktop suite and standalone CPU benchmarks.
import { spawn } from "node:child_process";
import { createReadStream, existsSync, mkdtempSync, readFileSync } from "node:fs";
import { rm } from "node:fs/promises";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { extname, join, resolve, sep } from "node:path";
import { setTimeout as sleep } from "node:timers/promises";
import { pulmuAssetRange } from "./pulmu-range.mjs";

export function fixtureServer(dir, overrides = new Map()) {
  return createServer((req, res) => {
    const pinned = overrides.get(new URL(req.url, "http://localhost").pathname);
    if (pinned) {
      res.writeHead(200,{'Content-Type':'application/octet-stream','Cross-Origin-Resource-Policy':'same-origin'});
      createReadStream(pinned).pipe(res);
      return;
    }
    const path = resolve(
      dir,
      "." +
        decodeURI(new URL(req.url, "http://localhost").pathname).replace(
          /\/$/,
          "/index.html",
        ),
    );
    if (!path.startsWith(dir + sep) || !existsSync(path)) {
      res.writeHead(404).end();
      return;
    }
    const range = pulmuAssetRange(req,res,path);
    res.writeHead(range ? 206 : 200, {
      "Content-Type":
        {
          ".js": "text/javascript",
          ".css": "text/css",
          ".html": "text/html",
          ".wasm": "application/wasm",
        }[extname(path)] || "application/octet-stream",
      "Cross-Origin-Opener-Policy": "same-origin",
      "Cross-Origin-Embedder-Policy": "require-corp",
    });
    createReadStream(path,range).pipe(res);
  });
}

async function until(check, attempts=160) {
  for (let i = 0; i < attempts; i++) {
    const result = await check();
    if (result) return result;
    await sleep(100);
  }
  throw Error("Timed out: " + check);
}

export async function withDesktopBrowser(servers, test) {
  const chromePath =
    process.env.CHROME || process.env.EXECUTE_TEST_CHROME ||
    (process.platform === "darwin"
      ? "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"
      : process.platform === "win32"
        ? join(process.env.ProgramFiles ?? "C:/Program Files", "Google/Chrome/Application/chrome.exe")
        : "google-chrome");
  const profile = mkdtempSync(join(tmpdir(), "execute-desktop-"));
  let socket, chrome, testFailure;
  try {
    for (const server of servers) {
      await new Promise((resolve, reject) => {
        server.once("error", reject);
        server.listen(0, "127.0.0.1", resolve);
      });
    }
    chrome = spawn(
      chromePath,
      [
        "--headless=new",
        "--remote-debugging-port=0",
        "--user-data-dir=" + profile,
        "--window-size=1280,900",
        "--no-first-run",
        "about:blank",
      ],
      { stdio: "ignore" },
    );
    let launchError;
    chrome.on("error", (error) => (launchError = error));
    await until(() => {
      if (launchError) throw launchError;
      return existsSync(join(profile, "DevToolsActivePort"));
    });
    const port = readFileSync(join(profile, "DevToolsActivePort"), "utf8").split(
      "\n",
    )[0];
    const pages = await (
      await fetch("http://127.0.0.1:" + port + "/json")
    ).json();
    socket = new WebSocket(
      pages.find((p) => p.type === "page").webSocketDebuggerUrl,
    );
    await new Promise((resolve, reject) => {
      socket.onopen = resolve;
      socket.onerror = reject;
    });
    // A rejected JIT module falls back to interpretation. Correct guest
    // output alone cannot detect a broken code generator.
    let jitFailure;
    let seq = 0;
    const pending = new Map();
    socket.onclose = () => {
      const error = { message: "Test browser disconnected" };
      for (const done of pending.values()) done({ error });
      pending.clear();
    };
    socket.onmessage = ({ data }) => {
      const message = JSON.parse(data),
        done = pending.get(message.id);
      if (message.method === "Log.entryAdded" &&
          /^(Pulmu (?:compiler |module )?unavailable|Pulmu compilation failed)/.test(message.params.entry.text))
        jitFailure ??= message.params.entry.text;
      if (done) {
        pending.delete(message.id);
        done(message);
      }
    };
    async function call(method, params = {}) {
      if (socket.readyState !== WebSocket.OPEN) throw Error("Test browser disconnected");
      const id = ++seq;
      const result = new Promise((resolve) => pending.set(id, resolve));
      socket.send(JSON.stringify({ method, params, id }));
      const reply = await result;
      if (jitFailure) throw Error(jitFailure);
      if (reply.error) throw Error(reply.error.message);
      return reply.result;
    }
    async function evaluate(expression) {
      const value = await call("Runtime.evaluate", {
        expression,
        returnByValue: true,
      });
      if (value.exceptionDetails)
        throw Error(value.exceptionDetails.exception?.description || expression);
      return value.result.value;
    }

    await call("Log.enable");
    // The XInput fixture expects a foreground desktop. Headless Chromium can
    // leave its only tab visible without keyboard focus.
    await call("Emulation.setFocusEmulationEnabled", {enabled:true});
    await test({ call, evaluate, until, profile });
  } catch (error) {
    testFailure = error;
    throw error;
  } finally {
    if (chrome?.pid && chrome.exitCode === null && chrome.signalCode === null) {
      // Let Chrome close its renderers and profile files. Killing the
      // parent first can leave the profile locked on Windows.
      const exit = new Promise((r) => chrome.once("exit", r));
      let fallback;
      if (socket?.readyState === WebSocket.OPEN) {
        socket.send(JSON.stringify({ id: 0, method: "Browser.close" }));
        fallback = setTimeout(() => chrome.kill(), 5000);
      } else {
        chrome.kill();
      }
      await exit;
      clearTimeout(fallback);
    }
    socket?.close();
    for (const server of servers) {
      server.closeAllConnections();
      server.close();
    }
    try {
      await rm(profile, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 });
    } catch (error) {
      // Report both failures if a locked file outlives a failed assertion.
      if (testFailure)
        throw new AggregateError([testFailure, error], "Desktop test and profile cleanup failed");
      throw error;
    }
  }
}
