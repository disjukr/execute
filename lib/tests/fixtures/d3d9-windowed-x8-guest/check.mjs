// CHROME=<absolute installed Chrome> node check.mjs <matching Execute build>
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {createHash} from "node:crypto";
import {access,mkdtemp,readFile,rm} from "node:fs/promises";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {isAbsolute,join,resolve} from "node:path";
import {setTimeout as sleep} from "node:timers/promises";
import {buildProbe} from "./build.mjs";

const executable=process.env.CHROME;
assert.ok(executable && isAbsolute(executable),
  "Set CHROME to the full path of an installed Chrome/Chromium executable.");
assert.ok(process.argv.length===3 || process.argv.length===4,
  "Usage: node check.mjs <matching Execute build> [sealed authored PE directory]");
await access(executable);

const build=resolve(process.argv[2]);
const root=resolve(import.meta.dirname,"../../../..");
const browser=join(root,"lib/browser");
const pagePath="/lib/tests/fixtures/d3d9-windowed-x8-guest/index.html";
const supplied=process.argv[3] && resolve(process.argv[3]);
const prepared=supplied || await mkdtemp(join(tmpdir(),"execute-x8-guest-pe-"));
const sealedHashes={
  "owned-x8-guest.exe":"995ed32f77b25247ff2f8c7c313a32e33e6c8343652df87eead56f2b88bf9dcc",
  "d3d9.dll":"1267531049cc52a13a1750ebde8e01f6099ec1d37df7a90b8b4a237ac9acdcbf",
};
const routes=new Map();
let profile;
const server=createServer((req,res)=>{
  const entry=req.method==="GET" ? routes.get(req.url) : undefined;
  if (!entry) { res.writeHead(404).end(); return; }
  res.writeHead(200,{
    "Content-Type":entry.type,
    "Cross-Origin-Opener-Policy":"same-origin","Cross-Origin-Embedder-Policy":"require-corp",
    "Cache-Control":"no-store",
  }).end(entry.bytes);
});
const add=async(path,file,type)=>{routes.set(path,{type,bytes:await readFile(file)});};
function bounded(promise,ms,message) {
  let timer;
  return Promise.race([promise,new Promise((_,reject)=>{
    timer=setTimeout(()=>reject(new Error(message)),ms);
  })]).finally(()=>clearTimeout(timer));
}
async function waitFor(check,ms,message) {
  const deadline=Date.now()+ms;
  do {
    const value=await check();
    if (value) return value;
    await sleep(40);
  } while (Date.now()<deadline);
  throw new Error(message);
}

let chrome,socket,exit,launchError,stderr="",nextId=0;
try {
  if (!supplied) await buildProbe(prepared);
  await add(pagePath,join(import.meta.dirname,"index.html"),"text/html; charset=utf-8");
  await add(pagePath.replace(/index[.]html$/,"probe.js"),join(import.meta.dirname,"probe.js"),"text/javascript");
  await add("/process-group.js",join(browser,"process-group.js"),"text/javascript");
  await add("/style.css",join(build,"style.css"),"text/css");
  for (const name of ["contract","d3d9-windowed-x8","d3d9-windowed-x8-admission","d3d9-windowed-x8-owner",
    "d3d9-windowed-x8-target-ops","d3d9-windowed-x8-target-reservation","webgl2-textures"])
    await add("/graphics/"+name+".js",join(browser,"graphics",name+".js"),"text/javascript");
  for (const name of ["process.wasm","process-server.wasm","server-worker.js","process-worker.js",
    "process-services.js","threads.js","pe.js","api-set-schema.js","run.js","kernelbase.dll","user32.dll","gdi32.dll"])
    await add("/assets/"+name,join(build,"assets",name),
      name.endsWith(".wasm") ? "application/wasm" : name.endsWith(".js") ? "text/javascript" : "application/octet-stream");
  for (const name of Object.keys(sealedHashes)) {
    const bytes=await readFile(join(prepared,name));
    if (supplied) assert.equal(createHash("sha256").update(bytes).digest("hex"),sealedHashes[name],
      "Refusing to serve any other prebuilt guest fixture: "+name);
    routes.set("/"+name,{bytes,type:"application/octet-stream"});
  }

  profile=await mkdtemp(join(tmpdir(),"execute-x8-guest-check-"));
  await new Promise((ok,fail)=>{server.once("error",fail);server.listen(0,"127.0.0.1",ok);});
  const url=`http://127.0.0.1:${server.address().port}${pagePath}`;
  // No profile reuse, browser policy changes, sandbox exceptions or forced GPU fallback.
  chrome=spawn(executable,["--headless=new","--remote-debugging-port=0","--no-first-run",
    "--no-default-browser-check","--user-data-dir="+profile,url],{stdio:["ignore","ignore","pipe"]});
  exit=new Promise(ok=>{
    chrome.once("exit",ok);
    chrome.once("error",error=>{launchError=error;ok();});
  });
  chrome.stderr.on("data",bytes=>{stderr=(stderr+bytes).slice(-4096);});
  const requireRunning=()=>{
    if (launchError) throw launchError;
    if (chrome.exitCode!==null || chrome.signalCode!==null)
      throw new Error(`Chrome exited ${chrome.exitCode ?? chrome.signalCode}\n${stderr}`);
  };
  const port=await waitFor(async()=>{
    requireRunning();
    try {
      const candidate=(await readFile(join(profile,"DevToolsActivePort"),"utf8")).split("\n")[0];
      return /^\d+$/.test(candidate) && candidate;
    } catch (error) { if (error.code!=="ENOENT") throw error; }
  },10000,"Chrome did not start its disposable local debugging endpoint");
  const target=await waitFor(async()=>{
    requireRunning();
    try {
      const tabs=await fetch(`http://127.0.0.1:${port}/json/list`,
        {signal:AbortSignal.timeout(1000)}).then(response=>response.json());
      return tabs.find(tab=>tab.type==="page" && tab.url===url);
    } catch (error) {
      if (!(error instanceof TypeError) && error.name!=="TimeoutError") throw error;
    }
  },8000,"Chrome did not open the expected private fixture page");
  const address=new URL(target.webSocketDebuggerUrl);
  assert.ok(address.protocol==="ws:" && address.hostname==="127.0.0.1" && address.port===port,
    "Refusing a debugging connection outside this local Chrome instance");
  socket=new WebSocket(address);
  await bounded(new Promise((ok,fail)=>{
    socket.addEventListener("open",ok,{once:true});
    socket.addEventListener("error",()=>fail(new Error("Chrome debugging handshake failed")),{once:true});
  }),5000,"Chrome debugging handshake timed out");

  async function evaluate(expression) {
    const id=++nextId;
    let listener;
    try {
      return await bounded(new Promise((ok,fail)=>{
        listener=({data})=>{
          const reply=JSON.parse(data);
          if (reply.id!==id) return;
          if (reply.error || reply.result?.exceptionDetails) {
            fail(new Error(JSON.stringify(reply.error??reply.result.exceptionDetails))); return;
          }
          ok(reply.result?.result?.value);
        };
        socket.addEventListener("message",listener);
        socket.send(JSON.stringify({id,method:"Runtime.evaluate",
          params:{expression,awaitPromise:true,returnByValue:true}}));
      }),3500,"Chrome did not answer the fixture evaluation");
    } finally { if (listener) socket.removeEventListener("message",listener); }
  }

  // The <pre id="result"> itself can appear as window.result by HTML's
  // named Window access. CDP marshals that element as {} before the Worker
  // writes the result. Only the fixture's visible terminal JSON is evidence.
  const terminalExpression=`(()=>{
    const marker=document.getElementById("result");
    const text=marker?.textContent;
    return marker?.localName==="pre" && text && text!=="Running" ? text : null;
  })()`;
  const reported=await waitFor(()=>evaluate(terminalExpression),30000,"Private authored guest fixture did not report");
  const result=JSON.parse(reported);
  assert.ok(result && typeof result==="object" && !Array.isArray(result),"Private renderer returned invalid JSON");
  assert.equal(result.error,undefined,result.error);
  assert.deepEqual([result.disabled,result.unassociated,result.unassociatedCalls,result.exit],[42,42,0,42]);
  assert.deepEqual(result.trace,[1,2,4,2,4,6]);
  assert.deepEqual(result.measurement,{generation:1,rgba:[92,57,162,255]});
  assert.deepEqual(result.presents?.map(value=>value.rgba),[[100,189,232,255],[210,77,92,255]]);
  assert.equal(result.initial?.length,4);
  assert.notDeepEqual(result.initial,result.presents[0].rgba);
  assert.deepEqual(result.afterClear,[result.initial,result.presents[0].rgba]);
  assert.deepEqual(result.beforePresent,result.afterClear);
  assert.equal(result.serials?.length,2);
  assert.ok(result.serials.every((serial,index)=>Number.isSafeInteger(serial) && serial>0 &&
    (index===0 || serial>result.serials[index-1]) &&
    result.presents[index].throughSerial>=serial),"expected each fenced result to include its guest Clear");
  assert.deepEqual(result.lifecycle,["surfaceClosed","targetReleased"]);
  assert.equal(result.targetUnavailableAfterClose,true);
  assert.equal(result.rendererLiveBeforeRelease,true);
  assert.equal(result.targetClosed,true);
  assert.equal(result.rendererClosed,true);
  assert.equal(result.webglReadbacks,0);
  console.log(JSON.stringify(result));
} finally {
  if (socket?.readyState===WebSocket.OPEN) {
    try { socket.send(JSON.stringify({id:++nextId,method:"Browser.close"})); } catch { /* own browser may have exited */ }
  }
  try { socket?.close(); } catch { /* no open debugging session */ }
  try {
    if (exit) {
      try { await bounded(exit,4000,"Chrome graceful shutdown timed out"); }
      catch {
        chrome.kill("SIGTERM"); // Only the process created above.
        await bounded(exit,3000,"Disposable Chrome instance did not exit");
      }
    }
  } finally {
    try {
      if (server.listening) {
        const stopped=new Promise(ok=>server.close(ok));
        server.closeAllConnections();
        await bounded(stopped,2000,"Loopback fixture server did not close");
      }
    } finally {
      try { if (profile) await rm(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100}); }
      finally { if (!supplied) await rm(prepared,{recursive:true,force:true,maxRetries:4,retryDelay:100}); }
    }
  }
}
