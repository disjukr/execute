import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {join} from "node:path";
import {runInThisContext} from "node:vm";
const [, ,runtime,capsule]=process.argv;
assert(runtime && capsule,"usage: node lib/wine/comctl32-string/check.mjs RUNTIME ARTIFACT");
const read=name=>readFileSync(join(runtime,"assets",name));
const artifact=name=>readFileSync(join(capsule,name));
const execute=runInThisContext([
  "process-services.js","pe.js","api-set-schema.js","run.js",
].map(name=>read(name).toString("utf8")).join("\n")+"\nrunExecutable");
const wasm=new WebAssembly.Module(read("process.wasm"));
const binary=artifact("probe.exe");
assert.throws(()=>execute(wasm,binary,()=>{},{libraries:{"kernelbase.dll":read("kernelbase.dll")},request(){return {status:2};}}),/comctl32\.dll/i);
for (const faults of [false,true]) {
  const exit=execute(wasm,binary,()=>{},{
    commandLine:"probe.exe "+Number(faults),
    libraries:{"comctl32.dll":artifact(faults ? "comctl32-oom.dll" : "comctl32.dll"),
      "kernelbase.dll":read("kernelbase.dll")},
    request(q) {
      if (q.op==="libraryOpen") return {status:2};
      if (q.op===7) return {status:0,values:[q.timeout]};
      throw Error("Unexpected guest host operation: "+q.op);
    },
  });
  assert.equal(exit,42,"AMD64 Str_SetPtrW ordinal; check numbered assertions in probe.c");
}
console.log("AMD64 Common Controls #236 copies real UTF-16 through registered local heap ownership and preserves the old string on allocation failure");
