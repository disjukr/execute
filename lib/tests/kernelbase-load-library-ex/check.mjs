import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {join} from "node:path";
import {runInNewContext,runInThisContext} from "node:vm";
const [, ,runtime,fixture,mode]=process.argv;
const assets=name=>readFileSync(join(runtime,"assets",name));
const load=name=>readFileSync(join(fixture,name));
const publish=runInNewContext(assets("process-services.js")+"\nRPC_SECTION_PUBLISH");
const module=new WebAssembly.Module(assets("process.wasm"));
const run=runInThisContext(["process-services.js","threads.js","pe.js","api-set-schema.js","run.js"]
  .map(assets).concat("runExecutable").join("\n"));
const app="c:\\fixture\\", sys="c:\\windows\\system32\\", altered="d:\\altered\\";
const images=new Map([
  ["d:\\working\\cwd-only.dll",load("app/useronly.dll")],
  ["d:\\working\\added.dll",load("app/useronly.dll")],
  ...["variant.dll","support.dll","useronly.dll","datafile.dll","altered-support.dll"].map(name=>[app+name,load("app/"+name)]),
  ...["variant.dll","support.dll","broken.dll"].map(name=>[sys+name,load("sys/"+name)]),
  ...["altered.dll","altered-support.dll"].map(name=>[altered+name,load("altered/"+name)]),
]);
for(const route of ["direct","api-set"]){
  const open=new Map(), queries=[];
  const directories=new Map(), sections=new Map(), frames=new Set();
  const dataPath=app+"datafile.dll", data=images.get(dataPath);
  const dataHandle=0x40000001;
  let dataOpen=false, dataOpens=0, dataBytes=0;
  let next=16;
  const invoke=()=>run(module,load(route+".exe"),()=>{throw Error("Unexpected guest output");},{
    imagePath:app+"probe.exe",libraries:{"kernelbase.dll":assets("kernelbase.dll")},hostFiles:true,
    request(q){
      switch(q.op){
        case publish:
          if (q.bytes) {
            assert.ok(q.bytes.buffer instanceof SharedArrayBuffer);
            // Handle zero detaches the view after the last handle is closed.
            if(q.handle) {
              frames.add(q.bytes.byteOffset);
              sections.set(q.handle,q.bytes);
            } else assert.ok(frames.delete(q.bytes.byteOffset));
          } else sections.delete(q.handle);
          return {status:0,values:[]};
        case "fileAttributes":{
          const path=q.path.toLowerCase();
          return {status:path==="d:\\working" ? 16 : images.has(path) ? 0x80 : 0xffffffff};
        }
        case "fileOpen":
          assert.equal(q.path.toLowerCase(),dataPath);
          assert.equal(q.access,0x80100080); // GENERIC_READ | SYNCHRONIZE | FILE_READ_ATTRIBUTES
          assert.equal(q.mode,3);
          assert.ok(!dataOpen);
          dataOpen=true;
          ++dataOpens;
          return {status:0,values:[dataHandle,data.length]};
        case "fileGetSize":
          assert.ok(dataOpen && q.handle===dataHandle);
          return {status:0,values:[data.length,0]};
        case "fileBeginRead":
          assert.ok(dataOpen && q.handle===dataHandle);
          assert.equal(q.offset,0);
          return {status:0,values:[0,Math.min(q.count,data.length)]};
        case "fileRead":{
          assert.ok(dataOpen && q.handle===dataHandle);
          const chunk=data.subarray(q.offset,q.offset+q.count);
          new Uint8Array(q.buffer).set(chunk);
          dataBytes+=chunk.length;
          return {status:0,values:[chunk.length]};
        }
        case "fileClose":
          assert.ok(dataOpen && q.handle===dataHandle);
          dataOpen=false;
          return {status:0};
        case "dllDirectory":
          if(q.cookie) return {status:directories.delete(q.cookie)?0:87};
          directories.set(++next,q.path.toLowerCase());
          return {status:0,values:[next]};
        case "libraryOpen":{
          const name=q.name.toLowerCase();
          queries.push(name);
          const alteredPath=q.alteredPath?.toLowerCase();
          if(name==="altered-support.dll") assert.equal(alteredPath,altered+"altered.dll");
          const searchDirectory=alteredPath ? alteredPath.slice(0,alteredPath.lastIndexOf("\\")+1) : app;
          const path=q.defaultDirs && directories.size ? [...directories.values()].at(-1)+"\\"+name :
            name==="cwd-only.dll" && !q.defaultDirs ? "d:\\working\\"+name :
            name.includes("\\") ? name : searchDirectory+name;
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
    assert.deepEqual(queries,["kernelbase.dll",altered+"altered.dll","altered-support.dll",
      "variant.dll","support.dll",sys+"variant.dll",sys+"support.dll",
      "useronly.dll",sys+"useronly.dll","does-not-exist.dll",sys+"broken.dll",sys+"useronly.dll",
      "cwd-only.dll","added.dll","cwd-only.dll","cwd-only.dll"]);
    assert.equal(directories.size,0);
    assert.equal(sections.size,0);
    assert.equal(frames.size,0);
    assert.equal(open.size,0);
    assert.equal(dataOpens,2);
    assert.equal(dataBytes,2*data.length);
    assert.equal(dataOpen,false);
  }
  console.log(JSON.stringify({route,mode:mode||"new",queries}));
}
