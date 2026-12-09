/* SPDX-License-Identifier: GPL-2.0-or-later */
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {once} from "node:events";
import {mkdtempSync, readFileSync, rmSync} from "node:fs";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {setTimeout as delay} from "node:timers/promises";

const [runtime, fixtures, flag = "--stock-missing", ...extra] = process.argv.slice(2);
if (!runtime || !fixtures || !process.env.CHROME || extra.length || !["--stock-missing", "--expect-behavior"].includes(flag))
    throw Error("Usage: CHROME=chromium node check-browser.mjs RUNTIME FIXTURES [--stock-missing|--expect-behavior]");
const encoded = (dir, name, type) => [readFileSync(join(dir, name)), type];
const binary = "application/octet-stream";
const js = "text/javascript";
const assets = ["api-set-schema.js", "pe.js", "process-services.js", "process-worker.js", "run.js",
    "server-worker.js", "threads.js", "process-server.wasm", "process.wasm", "kernelbase.dll"];
const paths = new Map([
    ["/", encoded(import.meta.dirname, "index.html", "text/html")],
    ["/process-group.js", encoded(join(import.meta.dirname, "../../../browser"), "process-group.js", js)],
    ...assets.map(name => ["/assets/" + name, encoded(join(runtime, "assets"), name,
        name.endsWith(".wasm") ? "application/wasm" : name.endsWith(".js") ? js : binary)]),
    ...["dependent-a.dll", "dependency-b.dll", "deps-exit-control.exe", "deps-combined.exe"].map(name =>
        ["/" + name, encoded(fixtures, name, binary)]),
]);
const server = createServer((req, res) => {
    const value = paths.get(new URL(req.url, "http://localhost").pathname);
    if (!value) return res.writeHead(404).end();
    res.writeHead(200, {"Content-Type": value[1], "Cache-Control": "no-store",
        "Cross-Origin-Opener-Policy": "same-origin", "Cross-Origin-Embedder-Policy": "require-corp"}).end(value[0]);
});
const profile = mkdtempSync(join(tmpdir(), "execute-deps-exit-browser-"));
let browser, socket, launchError;
try {
    server.listen(0, "127.0.0.1");
    await once(server, "listening");
    const url = "http://127.0.0.1:" + server.address().port + "/?mode=" + flag.slice(2);
    browser = spawn(process.env.CHROME, ["--headless", "--disable-background-networking", "--disable-extensions",
        "--no-first-run", "--remote-debugging-port=0", "--user-data-dir=" + profile, url], {stdio: "ignore", windowsHide: true});
    browser.on("error", error => { launchError = error; });
    browser.on("exit", (code, signal) => { launchError = Error("Chromium exited early: " + (signal ?? code)); });
    const port = await poll("CDP port", () => {
        try { return readFileSync(join(profile, "DevToolsActivePort"), "utf8").split("\n")[0]; }
        catch (error) { if (error.code !== "ENOENT") throw error; }
    });
    const tab = await poll("CDP tab", async () => {
        const list = await (await fetch("http://127.0.0.1:" + port + "/json", {signal: AbortSignal.timeout(3000)})).json();
        return list.find(tab => tab.type === "page" && tab.url === url);
    });
    socket = new WebSocket(tab.webSocketDebuggerUrl);
    await once(socket, "open", {signal: AbortSignal.timeout(5000)});
    let serial = 0;
    const callbacks = new Map();
    socket.onmessage = ({data}) => {
        const msg = JSON.parse(data), cb = callbacks.get(msg.id);
        if (!cb) return;
        if (msg.error?.message === "Cannot find default execution context") cb[0]();
        else if (msg.error) cb[1](Error(msg.error.message));
        else cb[0](msg.result?.result?.value);
    };
    const result = JSON.parse(await poll("guest observations", async () => {
        const id = ++serial;
        let timer;
        try {
            const value = new Promise((resolve, reject) => {
                callbacks.set(id, [resolve, reject]);
                timer = setTimeout(() => reject(Error("CDP read timed out")), 4000);
            });
            socket.send(JSON.stringify({id, method: "Runtime.evaluate", params: {
                expression: "document.querySelector('output')?.textContent", returnByValue: true,
            }}));
            return await value;
        } finally {
            clearTimeout(timer);
            callbacks.delete(id);
        }
    }));
    console.log(JSON.stringify(result));
    assert.deepEqual(result.observations?.[0], {mode: "C", code: 42, lines: [
        "dependency:attached-before-root", "stock:thread-exit-retained-both", "control:survived",
    ]});
    if (flag === "--stock-missing") {
        assert.equal(result.observations.length, 2);
        assert.deepEqual(result.observations[1], {mode: "R",
            error: "Error: Missing export FreeLibraryAndExitThread in api-ms-win-core-libraryloader-l1-1-0.dll " +
                "(loaded from kernelbase.dll), imported by C:\\Fixture\\deps-combined.exe", text: ""});
    } else {
        assert.deepEqual(result.observations.slice(1), [
            {mode: "R", code: 42, lines: ["dependency:attached-before-root", "retained:only-root-detached-dependency-callable",
                "retained:cleanup-detached-dependency-once", "control:survived"]},
            {mode: "F", code: 42, lines: ["dependency:attached-before-root",
                "cascade:root-then-dependency-detached-once", "control:survived"]},
        ]);
    }
} finally {
    if (socket?.readyState === WebSocket.OPEN) {
        try { socket.send(JSON.stringify({id: 1000000, method: "Browser.close"})); }
        catch {}
    }
    if (browser?.pid && browser.exitCode === null && browser.signalCode === null) {
        await Promise.race([once(browser, "close"), delay(1500)]);
        if (browser.exitCode === null && browser.signalCode === null) browser.kill();
    }
    socket?.close();
    if (server.listening) await new Promise(resolve => server.close(resolve));
    rmSync(profile, {recursive: true, force: true, maxRetries: 5, retryDelay: 200});
}
async function poll(label, read) {
    const end = performance.now() + 30000;
    while (performance.now() < end) {
        if (launchError) throw launchError;
        const result = await read();
        if (result) return result;
        await delay(100);
    }
    throw Error("Timed out waiting for " + label);
}
