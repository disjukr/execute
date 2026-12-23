// SPDX-License-Identifier: MIT
import {readFileSync} from "node:fs";
import {createServer} from "node:http";
import {withDesktopBrowser} from "../lib/tests/desktop-browser.mjs";

async function workerMain({dlls,peer,detail}) {
  const {prepare,launch}=await import("/runner.mjs");
  const read=async path=>{
    const response=await fetch(path);
    if (!response.ok) throw Error(path+" "+response.status);
    return new Uint8Array(await response.arrayBuffer());
  };
  const engines=[];
  for(const i of [0,1]) {
    engines.push(prepare({standalone:i===1,image:await read("/cpu"+i),
      source:new TextDecoder().decode(await read("/source"+i))}));
  }
  const probe=detail ? new WebAssembly.Module(await read("/probe")) : undefined;
  const libraries=Object.fromEntries(await Promise.all(dlls.map(async name=>[name,await read("/"+name)])));
  let previous,file;
  onmessage=async ({data:[name,index,trace]})=>{
    try {
      if(name!==previous) {
        file=await read("/case/"+name);
        previous=name;
      }
      postMessage({result:await launch(engines[index],file,libraries,trace ? probe : undefined,peer)});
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

export async function inBrowser({engines,files,libraries,probe,peer},measure) {
  // A fixed allowlist keeps paths outside this benchmark off the server.
  const assets=new Map([["/",["text/html","<!doctype html><title>Tier 1</title>"]],
    ["/runner.mjs",["text/javascript",readFileSync(new URL("./tier1-runner.mjs",import.meta.url))]]]);
  const config={dlls:Object.keys(libraries),detail:!!probe,peer};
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
