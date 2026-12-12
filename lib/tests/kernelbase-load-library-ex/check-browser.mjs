import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {once} from "node:events";
import {mkdtempSync,readFileSync,readdirSync,rmSync} from "node:fs";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {setTimeout as delay} from "node:timers/promises";

const [, ,runtime,fixture,mode]=process.argv;
const route=new Map([
  ["/", [join(import.meta.dirname,"browser.html"),"text/html"]],
  ["/probe.mjs", [join(import.meta.dirname,"probe.mjs"),"text/javascript"]],
  ["/process-group.js", [join(import.meta.dirname,"../../browser/process-group.js"),"text/javascript"]],
  ...readdirSync(join(runtime,"assets")).filter(name=>/\.(js|wasm)$/.test(name)).map(name=>[
    "/assets/"+name,[join(runtime,"assets",name),name.endsWith(".wasm")?"application/wasm":"text/javascript"]
  ]),
  ["/fixture/kernelbase.dll",[join(runtime,"assets/kernelbase.dll"),"application/octet-stream"]],
  ...["direct.exe","api-set.exe","app/variant.dll","app/support.dll","app/useronly.dll","app/datafile.dll",
    "sys/variant.dll","sys/support.dll","sys/broken.dll","app/altered-support.dll",
    "altered/altered.dll","altered/altered-support.dll"].map(name=>[
    "/fixture/"+name,[join(fixture,name),"application/octet-stream"],
  ]),
]);
const server=createServer((request,response)=>{
  const file=route.get(new URL(request.url,"http://localhost").pathname);
  if (!file) return response.writeHead(404).end();
  response.writeHead(200,{"Content-Type":file[1],"Cross-Origin-Opener-Policy":"same-origin",
    "Cross-Origin-Embedder-Policy":"require-corp","Cache-Control":"no-store"}).end(readFileSync(file[0]));
});
const profile=mkdtempSync(join(tmpdir(),"execute-load-library-ex-chromium-"));
let chrome, ws, launchError;
async function wait(probe) {
  for(let i=0;i<500;i++) {
    if (launchError) throw launchError;
    const observed=await probe();
    if(observed) return observed;
    await delay(100);
  }
  throw Error("Chromium loader search probe timed out");
}
try {
  server.listen(0,"127.0.0.1");
  await once(server,"listening");
  chrome=spawn(process.env.CHROME||"google-chrome",["--headless","--disable-background-networking",
    "--remote-debugging-port=0","--user-data-dir="+profile,
    "http://127.0.0.1:"+server.address().port+"/"+(mode==="stock"?"?stock":"")],{stdio:"ignore"});
  chrome.on("error",error=>{launchError=error;});
  const portFile=join(profile,"DevToolsActivePort");
  const port=await wait(()=>{
    try {
      const [port,path]=readFileSync(portFile,"utf8").split(/\r?\n/);
      return path && /^\d+$/.test(port) && port;
    } catch (error) {
      // Chromium can hold the newly created file exclusively on Windows.
      if (error.code!=="ENOENT" && error.code!=="EBUSY") throw error;
    }
  });
  const pages=await (await fetch("http://127.0.0.1:"+port+"/json")).json();
  ws=new WebSocket(pages.find(page=>page.type==="page").webSocketDebuggerUrl);
  await once(ws,"open");
  const pending=new Map();
  let id=0;
  ws.onmessage=({data})=>{
    const response=JSON.parse(data);
    pending.get(response.id)?.(response.result);
    pending.delete(response.id);
  };
  const result=await wait(async()=>{
    const tag=++id, reply=new Promise(ok=>pending.set(tag,ok));
    ws.send(JSON.stringify({id:tag,method:"Runtime.evaluate",params:{
      expression:"document.querySelector('#result')?.textContent",returnByValue:true,
    }}));
    const value=(await reply)?.result?.value;
    return value&&value!=="Running"&&value;
  });
  assert.match(result,/^{/,result);
  const parsed=JSON.parse(result);
  assert.deepEqual(parsed.result,mode==="stock"?["stockClosed","stockClosed"]:[42,42,42],result);
  console.log(JSON.stringify(parsed));
} finally {
  if (chrome?.pid && chrome.exitCode===null && chrome.signalCode===null) {
    const closed=once(chrome,"close");
    if (ws?.readyState===WebSocket.OPEN) {
      ws.send(JSON.stringify({id:1000000,method:"Browser.close"}));
      await Promise.race([closed,delay(2000,undefined,{ref:false})]);
    }
    if (chrome.exitCode===null && chrome.signalCode===null) chrome.kill();
    await closed;
  }
  ws?.close();
  if(server.listening) await new Promise(ok=>server.close(ok));
  rmSync(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100});
}
