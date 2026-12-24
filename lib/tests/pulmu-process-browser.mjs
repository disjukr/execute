// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { readFileSync, realpathSync } from "node:fs";
import { join } from "node:path";
import { fixtureServer, withDesktopBrowser } from "./desktop-browser.mjs";

import { checkStandaloneCompiler } from "./pulmu-browser-fixtures.mjs";

const root = realpathSync(process.argv[2]);
const module = new WebAssembly.Module(readFileSync(join(root, "assets/process.wasm")));
assert.equal(WebAssembly.Module.customSections(module, "execute.pulmu").length, 1);
const server = fixtureServer(root);
let launches=0;
server.prependListener("request",(req,res)=>{
  if (req.url!=="/assets/process-worker.js") return;
  res.setHeader("Cache-Control","no-store");
  ++launches;
});
await withDesktopBrowser([server], async ({ call, evaluate, until }) => {
  const base = "http://127.0.0.1:" + server.address().port;
  for (const arch of ["x64", "x86"]) {
    const url = base + "/tests/windows-shell.html?" + arch;
    await call("Page.navigate", { url });
    const result = await until(() => evaluate(`location.search === "?${arch}" && document.querySelector("#result")?.value`), 2400);
    assert.equal(result, "42", arch + " Windows controls " + result);
    console.log("Browser Pulmu " + arch + " Windows controls passed");
  }
  await checkStandaloneCompiler({ base, call, evaluate, until, workerCount:()=>launches });
});
