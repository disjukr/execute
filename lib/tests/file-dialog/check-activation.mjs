import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { runInThisContext } from "node:vm";

const [, ,runtime,capsule]=process.argv;
assert.ok(runtime && capsule,"usage: node lib/tests/file-dialog/check-activation.mjs RUNTIME_BUILD CAPSULE_BUILD");
const assets=name=>readFileSync(join(runtime,"assets",name));
const read=name=>readFileSync(join(capsule,name));
const run=runInThisContext([
  assets("process-services.js"),assets("pe.js"),assets("api-set-schema.js"),
  assets("run.js"),"runExecutable",
].join("\n"));
const module=new WebAssembly.Module(assets("process.wasm"));
const app=read("file-dialog-activation.exe");
const image=read("comdlg32.dll");
const alias="execute-guest-file-dialogs.dll";
const path="C:\\GuestFixture\\"+alias;
const imagePath="C:\\GuestFixture\\file-dialog-activation.exe";
for (const enabled of [false,true]) {
  let reads=0;
  const code=run(module,app,()=>{},{
    imagePath,
    commandLine:"file-dialog-activation.exe "+Number(enabled),
    registryProvider:true,
    libraries:{"kernelbase.dll":assets("kernelbase.dll"),"shell32.dll":assets("shell32.dll")},
    packageData:Object.freeze({executablePath:imagePath,packageFamilyName:"Fixture_abcdefghijklm",
      packageFullName:"Fixture_1.0.0.0_x64__abcdefghijklm",
      packageDirectories:[
        {fullName:"Fixture_1.0.0.0_x64__abcdefghijklm",path:"C:\\GuestFixture"},
        {fullName:"Fixture.Dependency_2.0.0.0_x64__76543210abcde",path:"D:\\Frameworks\\Fixture Dependency"},
      ],
      localFolder:"D:\\ApplicationData\\試験\\LocalState"}),
    request(q) {
      if (q.op==="libraryOpen") {
        assert.notEqual(q.name,"comdlg32.dll","guest's comdlg32 must not be shadowed");
        if (q.name!==alias) return {status:2};
        assert.ok(enabled,"no picker mapping while opt-out");
        new Uint16Array(q.pathBuffer).set(Uint16Array.from(path,c=>c.charCodeAt(0)));
        return {status:0,values:[1,image.length,path.length]};
      }
      if (q.op==="libraryRead") {
        ++reads;
        const bytes=image.subarray(q.offset,q.offset+q.count);
        new Uint8Array(q.buffer).set(bytes);
        return {status:0,values:[bytes.length]};
      }
      if (q.op==="libraryClose") return {status:0};
      if (q.op===7) return {status:0,values:[q.timeout]};
      throw Error("Unexpected host service request: "+q.op);
    },
  });
  assert.equal(code,42,"guest opt-in="+enabled);
  assert.equal(reads>0,enabled);
}
console.log("AMD64 explicit guest activation context scopes two file dialog factories and preserves original COM lookup without registry or host services");
