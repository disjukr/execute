/* SPDX-License-Identifier: GPL-2.0-or-later */
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {join} from "node:path";
import {runInThisContext} from "node:vm";
import {path,routes,nodeLines,missing} from "./cases.mjs";

const [runtime,fixture,mode]=process.argv.slice(2);
if (!runtime || !fixture || mode && mode!=="--expect-missing")
  throw Error("usage: check.mjs RUNTIME FIXTURE [--expect-missing]");
const asset=name=>readFileSync(join(runtime,"assets",name));
const module=new WebAssembly.Module(asset("process.wasm"));
const run=runInThisContext(["process-services.js","pe.js","api-set-schema.js","run.js"]
  .map(name=>asset(name).toString()).concat("runExecutable").join("\n"));
for(const route of routes){
  const image=readFileSync(join(fixture,route+".exe"));
  for(const commandLine of nodeLines){
    const requests=[];
    const runProbe=()=>run(module,image,()=>{throw Error("Unexpected guest output");},{
      imagePath:path,commandLine,libraries:{"kernelbase.dll":asset("kernelbase.dll")},
      request(q){
        requests.push(q.op);
        if(q.op==="libraryOpen") return {status:2};
        if(q.op===7) return {status:0,values:[q.timeout]};
        throw Error("Unexpected request: "+q.op);
      },
    });
    if(mode) assert.throws(runProbe,missing);
    else assert.equal(runProbe(),42,route);
    assert.ok(requests.every(op=>op==="libraryOpen" || op===7));
  }
}
console.log(mode ? "Node/Wasm: old KernelBase rejects both imports." :
  "Node/Wasm: both exact imports return the authored UTF-16 PEB buffer (default and explicit), with no command-line provider.");
