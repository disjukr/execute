import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {once} from "node:events";
import {existsSync,mkdtempSync,readFileSync,readdirSync,rmSync} from "node:fs";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {setTimeout as delay} from "node:timers/promises";

import {variants,routes as apiRoutes,cwds,expected} from "./cases.mjs";
const [runtime,fixture,mode="candidate"]=process.argv.slice(2);
if(!runtime||!fixture||!["prior","candidate","env"].includes(mode)) throw Error("usage: check-browser.mjs RUNTIME PE [prior|candidate|env]");
const routes=new Map([
  ["/",[join(import.meta.dirname,"browser.html"),"text/html"]],
  ["/cases.mjs",[join(import.meta.dirname,"cases.mjs"),"text/javascript"]],
  ["/process-group.js",[join(import.meta.dirname,"../../browser/process-group.js"),"text/javascript"]],
  ...readdirSync(join(runtime,"assets")).filter(n=>/\.(js|wasm|dll)$/.test(n)).map(n=>[
    "/assets/"+n,[join(runtime,"assets",n),n.endsWith(".wasm")?"application/wasm":
      n.endsWith(".js")?"text/javascript":"application/octet-stream"]]),
  ...apiRoutes.map(tag=>["/"+tag+".exe",[join(fixture,tag+".exe"),"application/octet-stream"]]),
  ...variants.map(n=>["/candidate/"+n,[join(fixture,n),"application/octet-stream"]]),
]);
const server=createServer((req,res)=>{
  const file=routes.get(new URL(req.url,"http://localhost").pathname);
  if(!file) return res.writeHead(404).end();
  res.writeHead(200,{"Content-Type":file[1],"Cross-Origin-Opener-Policy":"same-origin",
    "Cross-Origin-Embedder-Policy":"require-corp","Cache-Control":"no-store"}).end(readFileSync(file[0]));
});
const profile=mkdtempSync(join(tmpdir(),"execute-guest-lexical-path-browser-"));
let chrome,ws,failure;
async function wait(f){
  for(let i=0;i<600;++i){
    if(failure) throw failure;
    const v=await f(); if(v) return v;await delay(100);
  }
  throw Error("Timed out waiting for guest lexical path fixture");
}
try{
  server.listen(0,"127.0.0.1");await once(server,"listening");
  chrome=spawn(process.env.CHROME||"chromium",["--headless","--disable-background-networking",
    "--remote-debugging-port=0","--user-data-dir="+profile,"http://127.0.0.1:"+server.address().port+"/?mode="+mode],{stdio:"ignore"});
  chrome.on("error",e=>failure=e);
  const f=join(profile,"DevToolsActivePort"),port=await wait(()=>existsSync(f)&&readFileSync(f,"utf8").split("\n")[0]);
  const pages=await(await fetch("http://127.0.0.1:"+port+"/json")).json();
  ws=new WebSocket(pages.find(p=>p.type==="page").webSocketDebuggerUrl);await once(ws,"open");
  let id=0, pending=new Map();
  ws.onmessage=({data})=>{const r=JSON.parse(data);pending.get(r.id)?.(r.result);pending.delete(r.id);};
  const value=await wait(async()=>{
    const next=++id,result=new Promise(resolve=>pending.set(next,resolve));
    ws.send(JSON.stringify({id:next,method:"Runtime.evaluate",params:{returnByValue:true,
      expression:"document.querySelector('output')?.textContent"}}));
    const v=(await result)?.result?.value;return v&&v!=="running"&&v;
  });
  const r=JSON.parse(value);
  assert.deepEqual(r.results,expected(mode),value);
  console.log(value);
}finally{
  ws?.close();
  if(chrome?.pid&&chrome.exitCode===null&&chrome.signalCode===null){const done=once(chrome,"close");chrome.kill();await done;}
  if(server.listening){server.closeAllConnections();await new Promise(resolve=>server.close(resolve));}
  rmSync(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100});
}
