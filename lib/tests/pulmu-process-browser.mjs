// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { readFileSync, realpathSync } from "node:fs";
import { join } from "node:path";
import { fixtureServer, withDesktopBrowser } from "./desktop-browser.mjs";

const root = realpathSync(process.argv[2]);
const module = new WebAssembly.Module(readFileSync(join(root, "assets/process.wasm")));
assert.equal(WebAssembly.Module.customSections(module, "execute.pulmu").length, 1);
const server = fixtureServer(root);
await withDesktopBrowser([server], async ({ call, evaluate, until }) => {
  const base = "http://127.0.0.1:" + server.address().port;
  for (const arch of ["x64", "x86"]) {
    const url = base + "/tests/windows-shell.html?" + arch;
    await call("Page.navigate", { url });
    const result = await until(() => evaluate(`location.search === "?${arch}" && document.querySelector("#result")?.value`), 2400);
    assert.equal(result, "42", arch + " Windows controls " + result);
    console.log("Browser Pulmu " + arch + " Windows controls passed");
  }
  for (const fixture of ["hot", "threads", "locks", "branch", "math"]) {
    await call("Page.navigate", { url: "about:blank" });
    await until(() => evaluate("location.href === 'about:blank'"));
    await call("Page.navigate", { url: base + "/tests/pulmu.html?" + fixture + "#quiet" });
    const status = await until(() => evaluate(`(() => {
      const output = document.querySelector("output#status");
      if (!output || output.textContent === "Running") return null;
      return { result: output.textContent, isolated: crossOriginIsolated };
    })()`), 2400);
    assert(status.isolated, fixture);
    assert.equal(status.result, "Exit code 42", fixture + " " + status.result);
    console.log("Browser Pulmu " + fixture + " passed");
  }
});
