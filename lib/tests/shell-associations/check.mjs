import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { runInThisContext } from "node:vm";
import { scopedRegistry } from "./registry.mjs";
import { assertAugmentation } from "./pe-contract.mjs";

const [, ,runtime,capsule,propsys,...args]=process.argv;
const combined=args[0]==="--combined";
const [oldPropsys,...extra]=combined ? args.slice(1) : args;
assert.equal(extra.length,0);
assert.ok(runtime&&capsule&&propsys,
  "usage: node lib/tests/shell-associations/check.mjs RUNTIME_BUILD CAPSULE_BUILD KEYSTORE_PROPSYS_DLL [--combined] [OLD_PROPSYS_DLL]");
const read=name=>readFileSync(join(runtime,"assets",name));
const run=runInThisContext([
  "process-services.js","pe.js","api-set-schema.js","run.js",
].map(read).concat("runExecutable").join("\n"));
const wasm=new WebAssembly.Module(read("process.wasm"));
const image=readFileSync(join(capsule,"shell-association.exe"));
const libraries={"shell32.dll":readFileSync(join(capsule,"shell32.dll")),"kernelbase.dll":read("kernelbase.dll")};
assertAugmentation(read("shell32.dll"),libraries["shell32.dll"],{combined});

assert.throws(()=>run(wasm,image,()=>{},{libraries:{"shell32.dll":read("shell32.dll"),"kernelbase.dll":read("kernelbase.dll")}}),
  /Missing export #778 in SHELL32\.dll/i);
const propsysImage=readFileSync(propsys);
const oldImage=oldPropsys && readFileSync(oldPropsys);
const hostPath="C:\\windows\\system32\\propsys.dll";
const cases=[[0,false],[1,false],[2,false],[3,false],[1,true]];
if (oldImage) cases.push([1,false,true]);
for (const [mode,hostFirst,red] of cases) {
  const log=[],openedImages=[];
  const source=scopedRegistry(log,mode===2);
  const open=new Map();
  let next=1;
  function request(q) {
    if (q.op==="libraryOpen") {
      if (!hostFirst || q.name.toLowerCase()!=="propsys.dll") return {status:2};
      assert.ok(log.some(([op,path,name])=>op==="read" && path==="Fixture.Prog" && name==="PreviewDetails"));
      new Uint16Array(q.pathBuffer).set(Uint16Array.from(hostPath,c=>c.charCodeAt(0)));
      openedImages.push("open");
      return {status:0,values:[0x40000000,propsysImage.length,hostPath.length]};
    }
    if (q.op==="libraryRead") {
      assert.ok(hostFirst && q.handle===0x40000000);
      openedImages.push("read");
      new Uint8Array(q.buffer).set(propsysImage.subarray(q.offset,q.offset+q.count));
      return {status:0,values:[q.count]};
    }
    if (q.op==="libraryClose") {
      assert.ok(hostFirst && q.handle===0x40000000);
      openedImages.push("close");
      return {status:0};
    }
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
    libraries:mode===1 ? {...libraries,"propsys.dll":hostFirst ? read("shell32.dll") : red ? oldImage : propsysImage} : libraries,
    registryProvider:mode!==0,request,
  }),red ? 31 : 42,red ? "previous Propsys fails named description lookup" : "guest fixture mode "+mode);
  assert.equal(open.size,0);
  assert.deepEqual(openedImages,hostFirst
    ? ["open",...Array(Math.ceil(propsysImage.length/65536)).fill("read"),"close"] : []);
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
    if (red) {
      assert.equal(log.length,6,"Prior Propsys stops at named description, after the first real #778 call");
      continue;
    }
    assert.deepEqual(log.slice(6,12),[
      ["open",".consumer"],["read",".consumer",""],["read",".consumer",""],
      ["open","Fixture.Consumer"],["read","Fixture.Consumer","PreviewDetails"],["read","Fixture.Consumer","PreviewDetails"],
    ]);
    assert.deepEqual(log.slice(-3),[
      ["open","Fixture.Parser"],["read","Fixture.Parser","PreviewDetails"],["read","Fixture.Parser","PreviewDetails"],
    ]);
  }
}
console.log("AMD64 ordinal #778 and the guest Propsys named description/#408 APIs compose through the scoped COMDLG-style consumer; default stays unchanged");
