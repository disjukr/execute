// Test the opted-in capsule against a real AMD64 guest. The test-only
// broker deliberately is not installed in the shipped runtime.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { setTimeout as delay } from "node:timers/promises";
import { Worker, isMainThread, parentPort, workerData } from "node:worker_threads";
import { runInThisContext } from "node:vm";

const testDispatch=String.raw`
      if (op===85) {
        if (!options.testPicker) return 0x80004001;
        const u32=offset=>Number(core.gather(reply,BigInt(offset),4));
        const pointer=offset=>core.gather(reply,BigInt(offset),8);
        const field=offset=>{
          const ptr=pointer(offset);
          return ptr ? guestString(ptr,true,1024) : undefined;
        };
        const count=u32(4), index=u32(8), capacity=u32(12);
        if (arg>1 || count>32 || index>count || capacity!==260) return 0x80070057;
        const entries=pointer(64), filters=[];
        for (let i=0;i<count;++i) {
          const start=entries+BigInt(16*i);
          const name=core.gather(start,0n,8), pattern=core.gather(start,8n,8);
          filters.push({name:guestString(name,true,1024),pattern:guestString(pattern,true,1024)});
        }
        const answer=options.testPicker({
          mode:arg===0?'open':'save',owner:hwnd>>>0,options:u32(0),folder:field(16),
          filename:field(24),title:field(32),defaultExtension:field(40),okLabel:field(48),
          filenameLabel:field(56),filters,filterIndex:index,
        });
        if (answer.status) return answer.status;
        const dst=pointer(72), {path,flags}=answer;
        if (!dst || !path || path.length>=capacity || path.includes('\0') || flags&~3) return 0x80070057;
        for (let i=0;i<path.length;++i) core.scatter(dst,BigInt(2*i),2,BigInt(path.charCodeAt(i)));
        core.scatter(dst,BigInt(2*path.length),2,0n);
        core.scatter(reply,80n,4,BigInt(flags));
        return 0;
      }`;

const workdir="C:\\Workspace", textfile=workdir+"\\日本.txt";
const existing=workdir+"\\Existing.txt", fresh=workdir+"\\New.txt", wrong=workdir+"\\bad.exe";
if (!isMainThread) {
  const { runtime, capsule, enabled }=workerData;
  const read=path=>readFileSync(join(runtime,"assets",path));
  const source=read("run.js").toString();
  const marker="    guiRequest(hwnd,op,arg,reply) {";
  assert.ok(source.includes(marker),"test bridge injection point changed");
  const run=runInThisContext([
    read("process-services.js"),read("pe.js"),read("api-set-schema.js"),
    source.replace(marker,()=>marker+testDispatch),"runExecutable",
  ].join("\n"));
  const libraries=Object.fromEntries(["shell32.dll","kernelbase.dll"].map(name=>[name,read(name)]));
  libraries["comdlg32.dll"]=readFileSync(join(capsule,"comdlg32.dll"));
  const visits=[];
  const resolver={
    libraries,commandLine:"file-dialog-fixture.exe "+Number(enabled),
    testPicker:enabled ? request=>{
      const exchange=new SharedArrayBuffer(16+520);
      const fields=new Int32Array(exchange,0,4);
      parentPort.postMessage({kind:"pick",request,exchange});
      if (Atomics.wait(fields,0,0,8000)==="timed-out") throw Error("No async response");
      const chars=new Uint16Array(exchange,16,fields[3]);
      return {status:fields[1]>>>0,flags:fields[2],path:String.fromCharCode(...chars)};
    } : undefined,
    request(q) {
      if (q.op==="libraryOpen") return {status:2};
      if (q.op===7) return {status:0,values:[q.timeout]};
      assert.equal(q.op,"guestStat");
      visits.push(q.path);
      if (q.path===workdir) return {status:0};
      if ([textfile,existing,wrong].includes(q.path)) return {status:1};
      return {status:0x80070002};
    },
  };
  const code=run(new WebAssembly.Module(read("process.wasm")),
    readFileSync(join(capsule,"file-dialog-fixture.exe")),()=>{},resolver);
  parentPort.postMessage({kind:"done",code,visits});
} else {
  const [, ,runtime,capsule]=process.argv;
  assert.ok(runtime && capsule,"usage: node lib/tests/file-dialog/check.mjs RUNTIME_BUILD CAPSULE_BUILD");
  const choices=[
    {status:0x800704c7}, // Explicit user cancel.
    {path:textfile},
    {path:workdir+"\\..\\unexpected.txt"}, // Broken provider result: no stat or success.
    {path:wrong},
    {path:fresh,flags:0}, // A destination not verified writable.
    {path:existing,flags:2}, // No user consent to overwrite.
    {path:existing,flags:3},
    {path:fresh,flags:2},
  ];
  for (const enabled of [false,true]) {
    let picked=0;
    const worker=new Worker(new URL(import.meta.url),{workerData:{runtime,capsule,enabled}});
    try {
      const done=await new Promise((resolve,reject)=>{
        worker.on("error",reject);
        worker.on("message",message=>{
          if (message.kind==="done") return resolve(message);
          void (async ()=>{
            assert.equal(message.kind,"pick");
            assert.equal(enabled,true);
            const index=picked++, mode=index<4 ? "open" : "save", choice=choices[index];
            assert.ok(choice);
            assert.deepEqual(message.request, mode==="open" ? {
              mode,owner:0,options:0x1044,folder:workdir,filename:"suggestion.txt",
              title:"Open guest document",defaultExtension:undefined,okLabel:"Open file",filenameLabel:"Guest file",
              filters:[{name:"Text documents",pattern:"*.txt;*.md"}],filterIndex:1,
            } : {
              mode,owner:0,options:0x880a,folder:undefined,filename:"New.txt",title:"Save guest document",
              defaultExtension:"txt",okLabel:undefined,filenameLabel:undefined,filters:[],filterIndex:0,
            });
            // Simulate the browser waiting for an explicit user response
            // on the other side of the boundary while the guest is blocked.
            await delay(5);
            const fields=new Int32Array(message.exchange,0,4);
            const text=new Uint16Array(message.exchange,16,260);
            fields[1]=choice.status ?? 0; fields[2]=choice.flags ?? 0;
            if (choice.path) {
              fields[3]=choice.path.length;
              for (let i=0;i<choice.path.length;++i) text[i]=choice.path.charCodeAt(i);
            }
            Atomics.store(fields,0,1);
            Atomics.notify(fields,0,1);
          })().catch(reject);
        });
      });
      assert.equal(done.code,42);
      assert.equal(picked,enabled ? choices.length : 0);
      assert.deepEqual(done.visits,enabled ? [
        workdir,workdir,textfile,workdir,wrong,
        workdir,fresh,workdir,existing,workdir,existing,workdir,fresh,
      ] : []);
    } finally { await worker.terminate(); }
  }
  console.log("Opted-in AMD64 class factory, async select/cancel, Unicode Shell results and guarded non-writing Save passed");
}
