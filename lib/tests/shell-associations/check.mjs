import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { runInThisContext } from "node:vm";
import { scopedRegistry } from "./registry.mjs";

const [, ,runtime,capsule,propsys]=process.argv;
assert.ok(runtime&&capsule&&propsys,
  "usage: node lib/tests/shell-associations/check.mjs RUNTIME_BUILD CAPSULE_BUILD KEYSTORE_PROPSYS_DLL");
const read=name=>readFileSync(join(runtime,"assets",name));
const run=runInThisContext([
  "process-services.js","pe.js","api-set-schema.js","run.js",
].map(read).concat("runExecutable").join("\n"));
const wasm=new WebAssembly.Module(read("process.wasm"));
const image=readFileSync(join(capsule,"shell-association.exe"));
const libraries={"shell32.dll":readFileSync(join(capsule,"shell32.dll")),"propsys.dll":readFileSync(propsys)};

assert.throws(()=>run(wasm,image,()=>{},{libraries:{"shell32.dll":read("shell32.dll"),"kernelbase.dll":read("kernelbase.dll")}}),
  /Missing export #778 in SHELL32\.dll/i);
for (const mode of [0,1,2]) {
  const log=[];
  const source=scopedRegistry(log,mode===2);
  const open=new Map();
  let next=1;
  function request(q) {
    if (q.op==="libraryOpen") return {status:2};
    if (q.op===7) return {status:0,values:[q.timeout]};
    assert.equal(mode!==0,true,"No configured provider was called");
    if (q.op==="registryOpen") {
      assert.equal(q.handle,0x80000000);
      assert.equal(q.access,1);
      assert.equal(open.size,0);
      const key={hive:"HKEY_CLASSES_ROOT",view:64,path:q.path};
      let exists;
      try {exists=source.hasKey(key);} catch {return {status:5};}
      if (!exists) return {status:2};
      const handle=next++;
      open.set(handle,key);
      return {status:0,values:[handle]};
    }
    const key=open.get(q.handle);
    assert.ok(key);
    if (q.op==="registryClose") {
      open.delete(q.handle);
      return {status:0};
    }
    assert.equal(q.op,"registryQuery");
    assert.ok(["","PreviewDetails","Details"].includes(q.name));
    const value=source.readValue(key,q.name);
    if (!value) return {status:2};
    if (q.buffer) {
      assert.equal(q.capacity,value.bytes.length);
      new Uint8Array(q.buffer).set(value.bytes);
    }
    return {status:0,values:[value.type,value.bytes.length]};
  }
  assert.equal(run(wasm,image,()=>{},{
    imagePath:"C:\\Fixtures\\shell-association.exe",commandLine:"shell-association.exe "+mode,
    libraries,registryProvider:mode!==0,request,
  }),42,"guest fixture mode "+mode);
  assert.equal(open.size,0);
  if (mode===0) assert.deepEqual(log,[]);
  if (mode===2) assert.deepEqual(log,[
    ["open",".missing"],["open","SystemFileAssociations\\.missing"],["open","*"],
    ["open","SystemFileAssociations\\.missing"],["open","*"],
  ]);
  if (mode===1) {
    assert.deepEqual(log.slice(0,6),[
      ["open",".probe"],["read",".probe",""],["read",".probe",""],
      ["open","Fixture.Prog"],["read","Fixture.Prog","PreviewDetails"],["read","Fixture.Prog","PreviewDetails"],
    ]);
    assert.ok(!log.some(([,key])=>key==="SystemFileAssociations\\.probe" || key==="Outside\\Key"));
    assert.deepEqual(log.slice(-3),[
      ["open","Fixture.Parser"],["read","Fixture.Parser","PreviewDetails"],["read","Fixture.Parser","PreviewDetails"],
    ]);
  }
}
console.log("AMD64 ordinal #778 guest selects genuine class data and returns a typed Propsys key store; default stays unchanged");
