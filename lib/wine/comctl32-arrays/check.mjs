import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {join} from "node:path";
import {runInThisContext} from "node:vm";
const [, ,runtime,capsule]=process.argv;
assert(runtime && capsule,"usage: node lib/wine/comctl32-arrays/check.mjs RUNTIME ARTIFACT");
const read=name=>readFileSync(join(runtime,"assets",name));
const artifact=name=>readFileSync(join(capsule,name));
const execute=runInThisContext([
  "process-services.js","pe.js","api-set-schema.js","run.js",
].map(name=>read(name).toString("utf8")).join("\n")+"\nrunExecutable");
const wasm=new WebAssembly.Module(read("process.wasm"));
const binary=artifact("probe.exe");
assert.throws(()=>execute(wasm,binary,()=>{},{request(){return {status:2};}}),/comctl32\.dll/i);
const exit=execute(wasm,binary,()=>{},{
  libraries:{"comctl32.dll":artifact("comctl32.dll")},
  request(q) {
    if (q.op==="libraryOpen") return {status:2};
    if (q.op===7) return {status:0,values:[q.timeout]};
    throw Error("Unexpected guest host operation: "+q.op);
  },
});
assert.equal(exit,42,"AMD64 DPA/DSA capsule; check numbered assertions in probe.c");
console.log("AMD64 Common Controls uses all 17 imported DPA/DSA ordinals, ordered callbacks, clone, growth and owned records");
