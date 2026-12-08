import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { runInThisContext } from "node:vm";

const [, ,runtime,capsule]=process.argv;
assert.ok(runtime && capsule,"usage: node lib/tests/winrt/check.mjs RUNTIME_BUILD CAPSULE_BUILD");
const assets=name=>readFileSync(join(runtime,"assets",name));
const read=name=>readFileSync(join(capsule,name));
const run=runInThisContext([
  assets("process-services.js"),assets("pe.js"),assets("api-set-schema.js"),assets("run.js"),"runExecutable",
].join("\n"));
const module=new WebAssembly.Module(assets("process.wasm"));
const dir="C:\\WinRtFixture\\", fixture="winrt-activate.exe", app=read(fixture);
const files=new Map(["execute-winrt-fixture.dll","execute-winrt-no-factory.dll"].map(name=>
  [(dir+name).toLowerCase(),read(name)]));
function execute(enable,supply=true) {
  const names=[], handles=new Map();
  let seq=1;
  const code=run(module,app,()=>{},{imagePath:dir+fixture,
    commandLine:fixture+" "+Number(enable),cwd:"D:\\OtherCwd\\",
    libraries:{"kernelbase.dll":assets("kernelbase.dll"),"ole32.dll":read("ole32.dll"),...(supply?{"combase.dll":read("combase.dll")}:{})},
    request(q) {
      if (q.op==="libraryOpen") {
        const name=q.name.toLowerCase();
        names.push(name);
        const image=files.get(name);
        if (!image) return {status:2};
        const handle=seq++;
        handles.set(handle,image);
        new Uint16Array(q.pathBuffer).set(Uint16Array.from(name,c=>c.charCodeAt(0)));
        return {status:0,values:[handle,image.length,name.length]};
      }
      if (q.op==="libraryRead") {
        const bytes=handles.get(q.handle).subarray(q.offset,q.offset+q.count);
        new Uint8Array(q.buffer).set(bytes);
        return {status:0,values:[bytes.length]};
      }
      if (q.op==="libraryClose") {
        assert.ok(handles.delete(q.handle));
        return {status:0};
      }
      if (q.op===7) return {status:0,values:[q.timeout]}; // guest delay service
      throw Error("Unexpected guest service request: "+q.op);
    },
  });
  assert.equal(code,42,"guest WinRT exit");
  assert.equal(handles.size,0);
  return names.filter(n=>n.includes("execute-winrt"));
}
assert.throws(()=>execute(true,false),/Missing dependency (combase|api-ms-win-core-winrt)/i);
assert.deepEqual(execute(false),[]);
const paths=execute(true);
assert.deepEqual(paths,["execute-winrt-missing.dll","execute-winrt-no-factory.dll","execute-winrt-fixture.dll"]
  .map(name=>(dir+name).toLowerCase()));
const apartmentCode=run(module,read("winrt-apartment-fixture.exe"),()=>{},{
  imagePath:dir+"winrt-apartment-fixture.exe",
  commandLine:"winrt-apartment-fixture.exe 0",
  libraries:{"kernelbase.dll":assets("kernelbase.dll"),
    "combase-apartment-fixture.dll":read("combase-apartment-fixture.dll"),
    "combase.dll":read("combase-apartment-forward.dll"),"ole32.dll":read("ole32-apartment.dll")},
  request(q) {
    if (q.op==="libraryOpen") return {status:2};
    if (q.op===7) return {status:0,values:[q.timeout]};
    throw Error("Unexpected apartment fixture host request: "+q.op);
  },
});
assert.equal(apartmentCode,42,"AMD64 sole-participant COM apartment lifecycle");
console.log("AMD64 opt-in WinRT: two isolated actctx cases, no default combase, exact DLL provenance, live QI/activation/Release, apartment/HRESULT negatives, Wine counted UTF-16 HSTRING text, forwarded task memory, GUID text and explicit sole-participant Co/Ro lifetime passed.");
