// SPDX-License-Identifier: MIT
import {readFileSync} from "node:fs";
import {createServer} from "node:http";
import {join} from "node:path";
import {withDesktopBrowser} from "../lib/tests/desktop-browser.mjs";

// Use a separate event loop, as in the Windows process server. A busy
// CPU worker may not yield to promises until a message is signalled.
async function startBroker({data:{module,jitNotifications,promote}}) {
  const cpu={jitNotifications,postMessage:message=>postMessage(message)};
  if (module) {
    const {createPulmuBaselineBroker}=await import("/process/pulmu-baseline.js");
    const {createPulmuCompiler}=await import("/pulmu/scheduler.js");
    const compile=createPulmuCompiler(()=>{
      const worker=new Worker("/pulmu-compiler-worker.js");
      worker.postMessage({kind:"pulmuInit",module});
      return worker;
    });
    const broker=createPulmuBaselineBroker(compile);
    const {createPulmuPageRegistry}=await import("/process/pulmu-pages.js");
    const pages=createPulmuPageRegistry({compile:promote ? compile : undefined});
    onmessage=({data})=>{
      // No file-backed cache. A previous run must never seed this one.
      if (data.kind==="pulmuPage") pages.handle(cpu,data);
      else if (data.kind==="pulmuBaseline") broker.handle(cpu,data,pages);
    };
    postMessage({ready:true,index:pages.index,heat:pages.heat});
    return;
  } else {
    const {createSharedJitCache}=await import("/browser/shared-jit.js");
    const update=createSharedJitCache(()=>[cpu]);
    onmessage=({data})=>update(cpu,data);
  }
  postMessage({ready:true});
}

async function workerMain({dlls,peer,detail,background,cpus}) {
  const {prepare,launch}=await import("/runner.mjs");
  const read=async path=>{
    const response=await fetch(path);
    if (!response.ok) throw Error(path+" "+response.status);
    return new Uint8Array(await response.arrayBuffer());
  };
  const engines=[];
  for(const i of [0,1]) {
    engines.push(prepare({...cpus[i],image:await read("/cpu"+i),
      source:new TextDecoder().decode(await read("/source"+i))}));
  }
  const probe=detail ? new WebAssembly.Module(await read("/probe")) : undefined;
  const client=background && (await import("/process/pulmu-baseline.js")).createPulmuBaselineClient;
  const pageClient=background && (await import("/process/pulmu-pages.js")).createPulmuPageClient;
  async function open(module,promote) {
    const worker=new Worker("/broker.mjs",{type:"module"});
    const jitNotifications=new Int32Array(new SharedArrayBuffer(4));
    const send=(...args)=>worker.postMessage(...args);
    const broker={baseline:module && client(send,true),send,close:()=>worker.terminate(),
      hasNotifications:()=>Atomics.load(jitNotifications,0)>0};
    await new Promise((resolve,reject)=>{
      worker.onerror=event=>reject(Error(event.message));
      worker.onmessage=({data})=>{
        if (!data.ready) return reject(Error(data.error));
        if (data.index) broker.pages=pageClient(data.index,send,promote,data.heat);
        resolve();
      };
      send({module,jitNotifications,promote});
    });
    worker.onmessage=({data})=>{
      if (data.kind==="pulmuPages") broker.pages.receive(data);
      else if (module) broker.baseline.receive(data);
      else broker.receive(data);
      Atomics.sub(jitNotifications,0,1);
    };
    return broker;
  }
  const libraries=Object.fromEntries(await Promise.all(dlls.map(async name=>[name,await read("/"+name)])));
  let previous,file;
  onmessage=async ({data:[name,index,trace]})=>{
    try {
      if(name!==previous) {
        file=await read("/case/"+name);
        previous=name;
      }
      const broker=background ? await open(engines[index].cpuCompiler,!!cpus[index].promote) : undefined;
      try {
        postMessage({result:await launch(engines[index],file,libraries,trace ? probe : undefined,peer,broker)});
      } finally { broker?.close(); }
    } catch(e) {
      postMessage({error:String(e.stack??e)});
    }
  };
  postMessage({result:true});
}

function connect() {
  if (!crossOriginIsolated) throw Error("Shared memory unavailable");
  const worker=new Worker("/worker.mjs",{type:"module"});
  // The benchmark issues exactly one request at a time.
  globalThis.sample=(request)=>new Promise((resolve,reject)=>{
    worker.onerror=e=>reject(Error(e.message));
    worker.onmessage=({data})=>data.error ? reject(Error(data.error)) : resolve(data.result);
    if (request) worker.postMessage(request);
  });
  return sample();
}

export async function inBrowser({engines,files,libraries,probe,peer,background},measure) {
  // A fixed allowlist keeps paths outside this benchmark off the server.
  const assets=new Map([["/",["text/html","<!doctype html><title>Tier 1</title>"]],
    ["/runner.mjs",["text/javascript",readFileSync(new URL("./tier1-runner.mjs",import.meta.url))]]]);
  const config={dlls:Object.keys(libraries),detail:!!probe,peer,background,
    cpus:engines.map(({standalone,tier,promote})=>({standalone,tier,promote}))};
  if (background) {
    for (const name of ["process/pulmu-baseline.js","process/pulmu-pages.js","process/pulmu-page-cache.js","process/pulmu-history.js",
      "pulmu/scheduler.js","browser/shared-jit.js"])
      assets.set("/"+name,["text/javascript",readFileSync(new URL("../lib/"+name,import.meta.url))]);
    assets.set("/broker.mjs",["text/javascript",
      "onmessage=e=>("+startBroker+")(e).catch(e=>postMessage({error:String(e.stack??e)}));"]);
    assets.set("/pulmu-compiler-worker.js",["text/javascript",
      readFileSync(join(engines[1].root,"assets/pulmu-compiler-worker.js"))]);
  }
  assets.set("/worker.mjs",["text/javascript",
    "("+workerMain+")("+JSON.stringify(config)+").catch(e=>postMessage({error:String(e.stack??e)}));"]);
  const binary=(key,bytes)=>assets.set(key,["application/octet-stream",bytes]);
  if(probe) binary("/probe",probe);
  for(const [i,engine] of engines.entries()) {
    binary("/cpu"+i,engine.image);
    binary("/source"+i,engine.source);
  }
  for(const [name,bytes] of Object.entries(libraries)) binary("/"+name,bytes);
  for(const [name,file] of files) binary("/case/"+name,file);
  const server=createServer((req,res)=>{
    const item=assets.get(req.url);
    if (!item) return res.writeHead(404).end();
    res.writeHead(200,{"Content-Type":item[0],"Cross-Origin-Opener-Policy":"same-origin",
      "Cross-Origin-Embedder-Policy":"require-corp","Cross-Origin-Resource-Policy":"same-origin"});
    res.end(item[1]);
  });
  await withDesktopBrowser([server],async ({call,evaluate,until})=>{
    const url="http://127.0.0.1:"+server.address().port+"/";
    await call("Page.navigate",{url});
    await until(async ()=>(await evaluate("location.href"))===url);
    async function invoke(expression) {
      const result=await call("Runtime.evaluate",{expression,awaitPromise:true,returnByValue:true});
      if (result.exceptionDetails) throw Error(result.exceptionDetails.exception?.description??result.exceptionDetails.text);
      return result.result.value;
    }
    await invoke("("+connect+")()");
    const {product,jsVersion}=await call("Browser.getVersion");
    await measure((...args)=>invoke("sample("+JSON.stringify(args)+")"),{browser:product,v8:jsVersion});
  });
}
