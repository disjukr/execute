/* SPDX-License-Identifier: GPL-2.0-or-later */
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {once} from "node:events";
import {existsSync,mkdtempSync,readFileSync,rmSync} from "node:fs";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {setTimeout as delay} from "node:timers/promises";

const [runtime,fixture,...flags]=process.argv.slice(2);
const controlOnly=flags[0]==="--control-only";
const unload=flags[0]==="--unload";
if (!runtime || !fixture || !process.env.CHROME || flags.length>(controlOnly || unload ? 1 : 0))
  throw Error("Usage: CHROME=chromium node check-browser.mjs RUNTIME FIXTURE [--control-only|--unload]");
const assets=["api-set-schema.js","pe.js","process-services.js","process-worker.js","run.js",
  "server-worker.js","threads.js","process-server.wasm","process.wasm",...unload ? ["kernelbase.dll"] : []];
const from = (dir,name) => readFileSync(join(dir,name));
const paths = new Map([
  ["/",[from(import.meta.dirname,"index.html"),"text/html"]],
  ["/process-group.js",[from(join(import.meta.dirname,"../../browser"),"process-group.js"),"text/javascript"]],
  ...assets.map(n=>
    ["/assets/"+n,[from(join(runtime,"assets"),n),n.endsWith(".wasm")?"application/wasm":"text/javascript"]]),
  ...["attach-control.dll","attach-fixture.exe",...unload ? ["breakpoint.exe"] :
    controlOnly ? [] : ["attach-reject.dll"]].map(n=>["/"+n,[from(fixture,n),"application/octet-stream"]]),
]);
const server=createServer((req,res)=>{
  const value=paths.get(new URL(req.url,"http://localhost").pathname);
  if (!value) return res.writeHead(404).end();
  res.writeHead(200,{"Content-Type":value[1],"Cache-Control":"no-store",
    "Cross-Origin-Opener-Policy":"same-origin","Cross-Origin-Embedder-Policy":"require-corp"}).end(value[0]);
});
const profile=mkdtempSync(join(tmpdir(),"execute-ordinary-loader-attach-browser-"));
let browser,socket,launchError;
async function until(f) {
  const deadline=performance.now()+65000;
  while (performance.now()<deadline) {
    if (launchError) throw launchError;
    const value=await f();
    if (value) return value;
    await delay(100);
  }
  throw Error("Ordinary loader attach browser probe timed out");
}
try {
  server.listen(0,"127.0.0.1");
  await once(server,"listening");
  browser=spawn(process.env.CHROME,["--headless","--disable-background-networking","--remote-debugging-port=0",
    "--user-data-dir="+profile,"http://127.0.0.1:"+server.address().port+"/"+(unload ? "?unload" : controlOnly ? "?control" : "")],{stdio:"ignore"});
  browser.on("error",e=>{launchError=e;});
  browser.on("exit",(code,signal)=>{launchError=Error("Chromium exited before the probe completed: "+(signal??code));});
  const portFile=join(profile,"DevToolsActivePort");
  const port=await until(()=>existsSync(portFile) && readFileSync(portFile,"utf8").split("\n")[0]);
  const tab=await until(async()=>{
    const res=await fetch("http://127.0.0.1:"+port+"/json",{signal:AbortSignal.timeout(5000)});
    if (!res.ok) throw Error("Chromium CDP target list: HTTP "+res.status);
    return (await res.json()).find(x=>x.type==="page" && x.webSocketDebuggerUrl);
  });
  socket=new WebSocket(tab.webSocketDebuggerUrl);
  await once(socket,"open",{signal:AbortSignal.timeout(5000)});
  let serial=0;
  const replies=new Map();
  socket.onmessage=({data})=>{
    const message=JSON.parse(data);
    const reply=replies.get(message.id);
    /* CDP can enumerate the target just before its first context exists. */
    if (message.error?.message==="Cannot find default execution context") reply?.resolve(null);
    else if (message.error) reply?.reject(Error("Chromium CDP: "+message.error.message));
    else reply?.resolve(message.result);
  };
  const got=JSON.parse(await until(async()=>{
    const id=++serial;
    let timer;
    try {
      const answer=new Promise((resolve,reject)=>{
        replies.set(id,{resolve,reject});
        timer=setTimeout(()=>reject(Error("Chromium CDP evaluation timed out")),5000);
      });
      socket.send(JSON.stringify({id,method:"Runtime.evaluate",
        params:{expression:"document.querySelector('output')?.textContent",returnByValue:true}}));
      return (await answer)?.result?.value;
    } finally {
      clearTimeout(timer);
      replies.delete(id);
    }
  }));
  console.log(JSON.stringify(got));
  assert.equal(got.observations?.length,controlOnly ? 1 : unload ? 5 : 3);
  const [control,reject,isolation,resumed,restart]=got.observations;
  assert.equal(control.mode,"C");
  assert.equal(control.code,42);
  assert.equal(control.lines[0],"load:returned-handle");
  assert.equal(control.lines[2],"lookup:returned-handle");
  assert.equal(control.lines[4],"lookup-ansi:returned-handle");
  assert.deepEqual(control.lines.slice(6),["control:reentrant-self-lookup","control:worker-before-and-after"]);
  if (unload) {
    assert.deepEqual(reject,{mode:"U",code:42,lines:["unload:references-detach-release-reload"]});
    assert.deepEqual(isolation,{mode:"B",code:0x80000003,lines:[""]});
    assert.deepEqual(resumed,{mode:"F",code:42,lines:["breakpoint:filter-resumed-and-debug-state-verified"]});
    assert.deepEqual(restart,{mode:"T",code:42,lines:["restart:registration-query-isolation-and-removal"]});
  }
  if (!controlOnly && !unload) assert.deepEqual(reject,{mode:"R",code:42,lines:[
    "load:returned-null","last-error:0000045a",
    "lookup:returned-null","last-error:0000007e",
    "lookup-ansi:returned-null","last-error:0000007e",
  ]});
  if (!controlOnly && !unload) assert.deepEqual(isolation,{mode:"S",code:42,lines:[
    "isolation:worker-rejected-owner-kept-control",
    "isolation:child-started-with-neither-name",
    "isolation:child-attached-control-and-hid-rejection",
    "isolation:owner-unchanged-after-child",
  ]});
} finally {
  socket?.close();
  if (browser?.pid && browser.exitCode===null && browser.signalCode===null) {
    const done=once(browser,"close"); browser.kill(); await done;
  }
  if (server.listening) await new Promise(ok=>server.close(ok));
  rmSync(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100});
}
