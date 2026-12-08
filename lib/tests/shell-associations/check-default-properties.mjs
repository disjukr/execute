import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { runInThisContext } from "node:vm";
import { scopedRegistry } from "./registry.mjs";

const [, ,runtime,capsule,clockFlag]=process.argv;
assert.ok(runtime&&capsule&&(!clockFlag||clockFlag==="--no-clock"),
  "usage: node lib/tests/shell-associations/check-default-properties.mjs RUNTIME CAPSULE [--no-clock]");
const read=name=>readFileSync(join(runtime,"assets",name));
const fixture=name=>readFileSync(join(capsule,name));
const run=runInThisContext([
  "process-services.js","pe.js","api-set-schema.js","run.js",
].map(read).concat("runExecutable").join("\n"));
const wasm=new WebAssembly.Module(read("process.wasm"));
const image=fixture("default-properties.exe");
const libraries={"shell32.dll":fixture("shell32.dll"),"kernelbase.dll":read("kernelbase.dll")};
assert.throws(()=>run(wasm,image,()=>{},{libraries:{...libraries,"shell32.dll":read("shell32.dll")}}),
  /Missing export SHAddDefaultPropertiesByExt .*shell32\.dll/i);

const oldClock=Date.now;
const injected=Date.UTC(2024,1,29,23,49,5,173);
const clock=BigInt(injected)*10000n+116444736000000000n;
try {
  Date.now=()=>injected;
  for (const [mode,externalClock] of [[0,false],[clockFlag?2:1,false],[3,false],[2,true]]) {
    const external=externalClock ? fixture("tests/compact-ntdll-fixture.dll") : null;
    const externalPath="C:\\Windows\\System32\\ntdll.dll";
    let externalReads=0;
    const log=[],source=scopedRegistry(log,mode===3),open=new Map();
    let next=1;
    function request(q) {
      if (q.op==="libraryOpen") {
        if (!external || q.name.toLowerCase()!=="ntdll.dll") return {status:2};
        new Uint16Array(q.pathBuffer).set(Uint16Array.from(externalPath,c=>c.charCodeAt(0)));
        return {status:0,values:[0x40000001,external.length,externalPath.length]};
      }
      if (q.op==="libraryRead") {
        assert.ok(external && q.handle===0x40000001);
        ++externalReads;
        new Uint8Array(q.buffer).set(external.subarray(q.offset,q.offset+q.count));
        return {status:0,values:[q.count]};
      }
      if (q.op==="libraryClose") {
        assert.ok(external && q.handle===0x40000001);
        return {status:0};
      }
      if (q.op===7) return {status:0,values:[q.timeout]};
      if (q.op==="registryOpen") {
        assert.equal(q.handle,0x80000000);
        assert.equal(q.access,1);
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
      assert.ok(["","SetDefaultsFor"].includes(q.name));
      const value=source.readValue(key,q.name);
      if (!value) return {status:2};
      if (q.buffer) new Uint8Array(q.buffer).set(value.bytes);
      return {status:0,values:[value.type,value.bytes.length]};
    }
    assert.equal(run(wasm,image,()=>{},{
      imagePath:"C:\\Fixtures\\default-properties.exe",commandLine:`default-properties.exe ${mode} ${clock} ${clock}`,
      libraries:mode===1||mode===2 ? {...libraries,"combase.dll":fixture("tests/combase.dll")} : libraries,
      registryProvider:true,request,
    }),42,"guest fixture mode "+mode);
    assert.equal(open.size,0);
    assert.equal(externalReads,external ? Math.ceil(external.length/65536) : 0);
    assert.ok(!log.some(([,path])=>path.startsWith("SystemFileAssociations") || path==="Volatile Environment"));
    if (mode===1) assert.ok(log.some(([,path,value])=>path==="*" && value==="SetDefaultsFor"));
  }
} finally {
  Date.now=oldClock;
}
console.log(clockFlag ? "Date defaults reject an unconfigured genuine guest clock with no store mutation"
  : "Live AMD64 UTC clock, authored PROPERTYKEY/VT_FILETIME defaults, preservation, and ownership verified");
