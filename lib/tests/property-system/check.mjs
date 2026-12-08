import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { runInThisContext } from "node:vm";

const [, ,runtime,capsule]=process.argv;
assert.ok(runtime&&capsule,"usage: node lib/tests/property-system/check.mjs RUNTIME_BUILD CAPSULE_BUILD");
const read=name=>readFileSync(join(runtime,"assets",name));
const artifact=name=>readFileSync(join(capsule,name));
const run=runInThisContext([
  read("process-services.js"),read("pe.js"),read("api-set-schema.js"),read("run.js"),"runExecutable",
].join("\n"));
const wasm=new WebAssembly.Module(read("process.wasm"));
const binary=artifact("tests/property-list.exe");
assert.throws(()=>run(wasm,binary,()=>{},{
  request(q) {
    if (q.op==="libraryOpen") return {status:2};
    if (q.op===7) return {status:0,values:[q.timeout]};
    throw Error("Unconfigured guest called an unexpected provider: "+q.op);
  },
}),/propsys\.dll/i);
for (const mode of [0,1,2]) {
  const libraries={"propsys.dll":artifact(mode===2 ? "tests/propsys-oom.dll" : "propsys.dll")};
  if (mode===1) libraries["combase.dll"]=artifact("tests/combase.dll");
  assert.equal(run(wasm,binary,()=>{},{
    imagePath:"C:\\Fixtures\\property-list.exe",
    commandLine:"property-list.exe "+mode,
    libraries,
    request(q) {
      if (q.op==="libraryOpen") return {status:2};
      if (q.op===7) return {status:0,values:[q.timeout]};
      throw Error("Property descriptions unexpectedly reached a host provider: "+q.op);
    },
  }),42);
}
console.log("Opt-in AMD64 propsys preserves distinct list/key-store ABI, ordered aggregation, canonical COM identity and failed-growth atomicity");
