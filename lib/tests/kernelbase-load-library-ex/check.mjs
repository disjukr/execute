import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {join} from "node:path";
import {runInThisContext} from "node:vm";
const [, ,runtime,fixture,mode]=process.argv;
const assets=name=>readFileSync(join(runtime,"assets",name));
const load=name=>readFileSync(join(fixture,name));
const module=new WebAssembly.Module(assets("process.wasm"));
const run=runInThisContext(["process-services.js","threads.js","pe.js","api-set-schema.js","run.js"]
  .map(assets).concat("runExecutable").join("\n"));
const app="c:\\fixture\\", sys="c:\\windows\\system32\\";
const images=new Map([
  ["d:\\working\\cwd-only.dll",load("app/useronly.dll")],
  ["d:\\working\\added.dll",load("app/useronly.dll")],
  ...["variant.dll","support.dll","useronly.dll"].map(name=>[app+name,load("app/"+name)]),
  ...["variant.dll","support.dll","broken.dll"].map(name=>[sys+name,load("sys/"+name)]),
]);
for(const route of ["direct","api-set"]){
  const open=new Map(), queries=[];
  const directories=new Map();
  let next=16;
  const invoke=()=>run(module,load(route+".exe"),()=>{throw Error("Unexpected guest output");},{
    imagePath:app+"probe.exe",libraries:{"kernelbase.dll":assets("kernelbase.dll")},
    request(q){
      switch(q.op){
        case "fileAttributes":
          assert.equal(q.path.toLowerCase(),"d:\\working");
          return {status:16};
        case "dllDirectory":
          if(q.cookie) return {status:directories.delete(q.cookie)?0:87};
          directories.set(++next,q.path.toLowerCase());
          return {status:0,values:[next]};
        case "libraryOpen":{
          const name=q.name.toLowerCase();
          queries.push(name);
          const path=q.defaultDirs && directories.size ? [...directories.values()].at(-1)+"\\"+name :
            name==="cwd-only.dll" && !q.defaultDirs ? "d:\\working\\"+name :
            name.includes("\\") ? name : app+name;
          const bytes=images.get(path);
          if(!bytes) return {status:2};
          new Uint16Array(q.pathBuffer).set(Uint16Array.from(path,c=>c.charCodeAt(0)));
          const handle=++next;
          open.set(handle,bytes);
          return {status:0,values:[handle,bytes.length,path.length,0]};
        }
        case "libraryRead":{
          const data=open.get(q.handle).subarray(q.offset,q.offset+q.count);
          new Uint8Array(q.buffer).set(data);
          return {status:0,values:[data.length]};
        }
        case "libraryClose":
          assert.ok(open.delete(q.handle));
          return {status:0};
        case 7:
          return {status:0,values:[q.timeout]};
        default: throw Error("Unexpected provider operation "+q.op);
      }
    }
  });
  if(mode==="stock"){
    assert.throws(invoke,/Missing export LoadLibraryExW in (?:kernelbase\.dll|api-ms-win-core-libraryloader-l1-1-0\.dll \(loaded from kernelbase\.dll\))/i);
    assert.deepEqual(queries,["kernelbase.dll"]);
  }else{
    assert.equal(invoke(),42,JSON.stringify({route,queries}));
    assert.deepEqual(queries,["kernelbase.dll","variant.dll","support.dll",sys+"variant.dll",sys+"support.dll",
      "useronly.dll",sys+"useronly.dll","does-not-exist.dll",sys+"broken.dll",sys+"useronly.dll",
      "cwd-only.dll","added.dll","cwd-only.dll","cwd-only.dll"]);
    assert.equal(directories.size,0);
    assert.equal(open.size,0);
  }
  console.log(JSON.stringify({route,mode:mode||"new",queries}));
}
