/* SPDX-License-Identifier: GPL-2.0-or-later */
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {once} from "node:events";
import {existsSync,mkdtempSync,readFileSync,readdirSync,rmSync} from "node:fs";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {setTimeout as delay} from "node:timers/promises";

const [runtime,fixture]=process.argv.slice(2);
if (!runtime || !fixture || !process.env.CHROME) throw Error("Usage: CHROME=... node check.mjs RUNTIME FIXTURE");
const from = (dir,name) => readFileSync(join(dir,name));
const paths = new Map([
  ["/",[from(import.meta.dirname,"index.html"),"text/html"]],
  ["/process-group.js",[from(join(import.meta.dirname,"../../browser"),"process-group.js"),"text/javascript"]],
  ...readdirSync(join(runtime,"assets")).filter(n=>/\.(?:wasm|js)$/.test(n)).map(n=>
    ["/assets/"+n,[from(join(runtime,"assets"),n),n.endsWith(".wasm")?"application/wasm":"text/javascript"]]),
  ...["exit-order-helper.dll","exit-order.exe"].map(n=>["/"+n,[from(fixture,n),"application/octet-stream"]]),
]);
const server=createServer((req,res)=>{
  const value=paths.get(new URL(req.url,"http://localhost").pathname);
  if (!value) return res.writeHead(404).end();
  res.writeHead(200,{"Content-Type":value[1],"Cache-Control":"no-store",
    "Cross-Origin-Opener-Policy":"same-origin","Cross-Origin-Embedder-Policy":"require-corp"}).end(value[0]);
});
const profile=mkdtempSync(join(tmpdir(),"execute-ordinary-exit-browser-"));
let browser,socket,launchError;
async function until(f) {
  for (let i=0;i<650;i++) {
    if (launchError) throw launchError;
    const value=await f();
    if (value) return value;
    await delay(100);
  }
  throw Error("Ordinary exit-order browser probe timed out");
}
try {
  server.listen(0,"127.0.0.1");
  await once(server,"listening");
  browser=spawn(process.env.CHROME,["--headless","--disable-background-networking","--remote-debugging-port=0",
    "--user-data-dir="+profile,"http://127.0.0.1:"+server.address().port+"/"],{stdio:"ignore"});
  browser.on("error",e=>{launchError=e;});
  const portFile=join(profile,"DevToolsActivePort");
  const port=await until(()=>existsSync(portFile) && readFileSync(portFile,"utf8").split("\n")[0]);
  const list=await (await fetch("http://127.0.0.1:"+port+"/json")).json();
  socket=new WebSocket(list.find(x=>x.type==="page").webSocketDebuggerUrl);
  await once(socket,"open");
  let serial=0;
  const replies=new Map();
  socket.onmessage=({data})=>{
    const message=JSON.parse(data);
    replies.get(message.id)?.(message.result);
    replies.delete(message.id);
  };
  const got=JSON.parse(await until(async()=>{
    const id=++serial,answer=new Promise(ok=>replies.set(id,ok));
    socket.send(JSON.stringify({id,method:"Runtime.evaluate",params:{expression:"document.querySelector('output')?.textContent",returnByValue:true}}));
    return (await answer)?.result?.value;
  }));
  const attach=["process:tls-attach","process:dll-attach"];
  assert.deepEqual(got,{observations:[
    {mode:"T",code:42,lines:[...attach,"thread:held-in-fls-unsignaled","thread:fls-tls-dll-detach-before-signal",
      "thread:independent-sibling-finished","process:tls-detach","process:dll-detach"]},
    {mode:"P",code:43,lines:[...attach,"process:explicit-exit","process:fls","process:tls-detach","process:dll-detach"]},
    {mode:"R",code:42,lines:[...attach,"image:worker-held-authored-return","image:worker-returned-to-authored-dll",
      "thread:held-in-fls-unsignaled","thread:fls-tls-dll-detach-before-signal",
      "thread:independent-sibling-finished","process:tls-detach","process:dll-detach"]},
  ]});
  console.log(JSON.stringify(got));
} finally {
  socket?.close();
  if (browser?.pid && browser.exitCode===null && browser.signalCode===null) {
    const done=once(browser,"close"); browser.kill(); await done;
  }
  if (server.listening) await new Promise(ok=>server.close(ok));
  rmSync(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100});
}
