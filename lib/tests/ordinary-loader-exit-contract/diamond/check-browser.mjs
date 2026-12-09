/* SPDX-License-Identifier: GPL-2.0-or-later */
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {once} from "node:events";
import {mkdtempSync, readFileSync, rmSync} from "node:fs";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {setTimeout as delay} from "node:timers/promises";

const [runtime, fixtures, ...rest] = process.argv.slice(2);
if (!runtime || !fixtures || rest.length || !process.env.CHROME)
    throw Error("Usage: CHROME=chromium node check-browser.mjs RUNTIME FIXTURES");
const assets = ["api-set-schema.js", "pe.js", "process-services.js", "process-worker.js", "run.js",
    "server-worker.js", "threads.js", "process-server.wasm", "process.wasm", "kernelbase.dll"];
const images = ["diamond-control.exe", ...["a", "b", "c", "d"].map(id => "diamond-" + id + ".dll")];
const files = new Map([
    ["/", [readFileSync(join(import.meta.dirname, "index.html")), "text/html"]],
    ["/process-group.js", [readFileSync(join(import.meta.dirname, "../../../browser/process-group.js")), "text/javascript"]],
    ...assets.map(name => ["/assets/" + name, [readFileSync(join(runtime, "assets", name)),
        name.endsWith(".wasm") ? "application/wasm" : name.endsWith(".js") ? "text/javascript" : "application/octet-stream"]]),
    ...images.map(name => ["/" + name, [readFileSync(join(fixtures, name)), "application/octet-stream"]]),
]);
const {promise, resolve, reject} = Promise.withResolvers();
const server = createServer(async (request, response) => {
    if (request.url === "/result" && request.method === "POST") {
        try {
            if (request.headers.origin !== "http://127.0.0.1:" + server.address().port)
                return response.writeHead(403).end();
            let text = "";
            for await (const chunk of request) {
                text += chunk;
                if (text.length > 4096) throw Error("Oversized fixture result");
            }
            const result = JSON.parse(text);
            response.writeHead(204).end();
            resolve(result);
        } catch (error) {
            response.writeHead(400).end();
            reject(error);
        }
        return;
    }
    const entry = files.get(request.url);
    if (!entry || request.method !== "GET") return response.writeHead(404).end();
    response.writeHead(200, {"Content-Type": entry[1], "Cache-Control": "no-store",
        "Cross-Origin-Opener-Policy": "same-origin", "Cross-Origin-Embedder-Policy": "require-corp"}).end(entry[0]);
});
const profile = mkdtempSync(join(tmpdir(), "execute-diamond-browser-"));
let browser, timer;
try {
    server.listen(0, "127.0.0.1");
    await once(server, "listening");
    browser = spawn(process.env.CHROME, ["--headless", "--disable-background-networking", "--disable-extensions",
        "--no-first-run", "--user-data-dir=" + profile, "http://127.0.0.1:" + server.address().port + "/"],
        {stdio: "ignore", windowsHide: true});
    browser.once("error", reject);
    browser.once("exit", (code, signal) => reject(Error("Chromium exited before reporting: " + (signal ?? code))));
    timer = setTimeout(() => reject(Error("Timed out waiting for Chromium fixture")), 30000);
    const result = await promise;
    console.log(JSON.stringify(result));
    const expected = {code: 42, lines: ["diamond:leaf-before-branches-before-root",
        "diamond:one-leaf-attach-one-shared-ticket-sequence"]};
    assert.deepEqual(result, {sessions: [expected, expected]});
} finally {
    clearTimeout(timer);
    if (browser?.pid && browser.exitCode === null && browser.signalCode === null) {
        browser.kill();
        await Promise.race([once(browser, "close"), delay(1500)]);
    }
    if (server.listening) await new Promise(resolve => server.close(resolve));
    rmSync(profile, {recursive: true, force: true, maxRetries: 5, retryDelay: 200});
}
