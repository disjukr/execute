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
const knownGap=flags[0]==="--known-gap";
if (!runtime || !fixture || !process.env.CHROME || flags.length>(knownGap ? 1 : 0))
  throw Error("Usage: CHROME=chromium node check-browser.mjs RUNTIME FIXTURE [--known-gap]");
const assets=["api-set-schema.js","pe.js","process-services.js","process-worker.js","run.js",
  "server-worker.js","threads.js","process-server.wasm","process.wasm"];
const from = (dir,name) => readFileSync(join(dir,name));
const paths = new Map([
  ["/",[from(import.meta.dirname,"index.html"),"text/html"]],
  ["/process-group.js",[from(join(import.meta.dirname,"../../browser"),"process-group.js"),"text/javascript"]],
  ...assets.map(n=>
    ["/assets/"+n,[from(join(runtime,"assets"),n),n.endsWith(".wasm")?"application/wasm":"text/javascript"]]),
  ...["retry-probe.exe","retry-root.dll","retry-child.dll","retry-child-incomplete.dll"].map(n=>["/"+n,[from(fixture,n),"application/octet-stream"]]),
]);
const server=createServer((req,res)=>{
  const value=paths.get(new URL(req.url,"http://localhost").pathname);
  if (!value) return res.writeHead(404).end();
  res.writeHead(200,{"Content-Type":value[1],"Cache-Control":"no-store",
    "Cross-Origin-Opener-Policy":"same-origin","Cross-Origin-Embedder-Policy":"require-corp"}).end(value[0]);
});
const profile=mkdtempSync(join(tmpdir(),"execute-ordinary-loader-import-retry-browser-"));
let browser,socket,launchError;
async function until(f) {
  const deadline=performance.now()+65000;
  while (performance.now()<deadline) {
    if (launchError) throw launchError;
    const value=await f();
    if (value) return value;
    await delay(100);
  }
  throw Error("Ordinary loader import retry browser probe timed out");
}
try {
  server.listen(0,"127.0.0.1");
  await once(server,"listening");
  browser=spawn(process.env.CHROME,["--headless","--disable-background-networking","--remote-debugging-port=0",
    "--user-data-dir="+profile,"http://127.0.0.1:"+server.address().port+"/"],{stdio:"ignore"});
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
  assert.equal(got.observations?.length,3);
  const [control,retry,preloaded]=got.observations;
  const ignoreSuccessLastError=(lines,label)=>lines.filter(line=>!line.startsWith(label));
  assert.deepEqual({...control,lines:ignoreSuccessLastError(control.lines,"first-error:")},{
    mode:"C",code:42,lookup:["root","child-good"],lines:["first-loaded:00000001","observe:58453231"],
  });
  assert.deepEqual(preloaded,{
    mode:"P",code:knownGap ? 44 : 42,lookup:["child-incomplete","root"],lines:[
      "owner-before:58453231","first-loaded:00000000","first-error:0000007f",
      "failed-root-visible:"+ (knownGap ? "00000001" : "00000000"),
      "same-child-owner:00000001","owner-after:4f574e52",
    ],
  });
  if (knownGap) assert.deepEqual(retry,{
    mode:"R",code:43,lookup:["root","child-incomplete"],lines:[
      "first-loaded:00000000","first-error:0000007f",
      "failed-root-visible:00000001","failed-child-visible:00000001",
      "retry-loaded:00000000","retry-error:0000007f",
    ],
  });
  else {
    /* The file adapter must be queried for corrected B. A's unchanged source
       bytes may come from either a fresh read or a legitimate source cache. */
    assert.deepEqual(retry.lookup.filter(name=>name!=="root"),["child-incomplete","child-good"]);
    assert.deepEqual(retry.lookup.slice(0,2),["root","child-incomplete"]);
    assert.deepEqual({...retry,lookup:undefined,lines:ignoreSuccessLastError(retry.lines,"retry-error:")},{
      mode:"R",code:42,lookup:undefined,lines:[
        "first-loaded:00000000","first-error:0000007f",
        "failed-root-visible:00000000","failed-child-visible:00000000",
        "retry-loaded:00000001","observe:58453231",
      ],
    });
  }
} finally {
  socket?.close();
  if (browser?.pid && browser.exitCode===null && browser.signalCode===null) {
    const done=once(browser,"close"); browser.kill(); await done;
  }
  if (server.listening) await new Promise(ok=>server.close(ok));
  rmSync(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100});
}
