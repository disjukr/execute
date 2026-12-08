import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {join} from "node:path";
import {runInThisContext} from "node:vm";
const [, ,runtime,capsule]=process.argv;
assert(runtime && capsule,"usage: node lib/wine/comctl32-notify/check-binding-red.mjs RUNTIME ARTIFACT");
const read=name=>readFileSync(join(runtime,"assets",name));
const artifact=name=>readFileSync(join(capsule,name));
const execute=runInThisContext([
  "process-services.js","pe.js","api-set-schema.js","run.js",
].map(name=>read(name).toString("utf8")).join("\n")+"\nrunExecutable");
const wasm=new WebAssembly.Module(read("process.wasm"));
const binary=artifact("probe.exe");
const libraries={"comctl32.dll":artifact("comctl32.dll")};
for (const name of ["kernelbase.dll","user32.dll","gdi32.dll"]) libraries[name]=read(name);
assert.throws(()=>execute(wasm,binary,()=>{},{libraries,request(q) {
  if (q.op==="libraryOpen") return {status:2};
  if (q.op===7) return {status:0,values:[q.timeout]};
  throw Error("Unexpected guest operation before mapping failed: "+q.op);
}}),/Missing export SendMessageW in user32\.dll .*imported by .*comctl32\.dll/i);
console.log("Expected red: real Common Controls ordinal 341 requires the missing USER32 SendMessageW binding");
