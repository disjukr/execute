// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { readFileSync, realpathSync } from "node:fs";
import { join } from "node:path";
import { fixtureServer, withDesktopBrowser } from "./desktop-browser.mjs";

import { checkStandaloneCompiler } from "./pulmu-browser-fixtures.mjs";
import { createPulmuPageCache } from "../../pulmu/runtime/memory/page-cache.mjs";

async function checkPageStorage(createCache) {
  const name="pulmu-cache-fixture";
  const legacy=await new Promise((resolve,reject)=>{
    const request=indexedDB.open(name,1);
    request.onerror=()=>reject(request.error);
    request.onupgradeneeded=()=>{
      const store=request.result.createObjectStore("modules");
      store.put({build:"old"},["exe",0]);
    };
    request.onsuccess=()=>resolve(request.result);
  });
  legacy.close();
  const cache=createCache({open:(_,version)=>indexedDB.open(name,version)},{moduleLimit:3,profileLimit:2});
  const original=await cache.read(["exe",0]);
  for (let i=1;i<=3;++i) await cache.write(["exe",i],{build:"test"});
  await cache.learn([[["app",1],{entry:1}],[["app",2],{entry:2}],[["app",3],{entry:3}]]);
  return [original?.build,await cache.list("exe"),(await cache.profiles("app")).map(row=>row.entry),
    await cache.profiles("other")];
}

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
  const storage=await call("Runtime.evaluate",{
    expression:`(${checkPageStorage})(${createPulmuPageCache})`,awaitPromise:true,returnByValue:true,
  });
  assert.equal(storage.exceptionDetails,undefined);
  assert.deepEqual(storage.result.value,
    ["old",[["exe",1],["exe",2],["exe",3]],[2,3],[]]);
  console.log("Browser Pulmu page cache migration and eviction passed");
  await checkStandaloneCompiler({ base, call, evaluate, until, workerCount:()=>launches });
});
