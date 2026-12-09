// CHROME=<installed chromium executable> node lib/tests/fixtures/d3d9-windowed-x8-owner/check.mjs
// Run only this isolated fixture, not the desktop suite or a guest app.
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {access,mkdtemp,readFile,rm} from "node:fs/promises";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {isAbsolute,join,resolve} from "node:path";
import {setTimeout as sleep} from "node:timers/promises";

const executable=process.env.CHROME;
assert.ok(executable && isAbsolute(executable),
  "Set CHROME to the full path of an installed Chrome/Chromium executable.");
await access(executable);

const root=resolve(import.meta.dirname,"../../../..");
const pagePath="/lib/tests/fixtures/d3d9-windowed-x8-owner/index.html";
const routes=new Map();
for (const path of [
  pagePath,"/lib/tests/fixtures/d3d9-windowed-x8-owner/probe-worker.js",
  ...["contract","d3d9-windowed-x8","d3d9-windowed-x8-admission",
    "d3d9-windowed-x8-owner","webgl2-textures"].map(name=>`/lib/browser/graphics/${name}.js`),
]) routes.set(path,await readFile(join(root,path.slice(1))));
const server=createServer((req,res)=>{
  const bytes=req.method==="GET" ? routes.get(req.url) : undefined;
  if (!bytes) { res.writeHead(404).end(); return; }
  res.writeHead(200,{
    "Content-Type":req.url.endsWith(".html") ? "text/html; charset=utf-8" : "text/javascript; charset=utf-8",
    "Cross-Origin-Opener-Policy":"same-origin","Cross-Origin-Embedder-Policy":"require-corp",
    "Cache-Control":"no-store",
  }).end(bytes);
});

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

const profile=await mkdtemp(join(tmpdir(),"execute-x8-owner-check-"));
let chrome,socket,exit,launchError,stderr="",nextId=0;
try {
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
  const reported=await waitFor(()=>evaluate(terminalExpression),15000,"Private renderer worker did not report");
  const result=JSON.parse(reported);
  assert.ok(result && typeof result==="object" && !Array.isArray(result),"Private renderer returned invalid JSON");
  assert.equal(result.error,undefined,result.error);
  assert.deepEqual(result,{
    samples:[{generation:1,rgba:[92,57,162,255]},{generation:2,rgba:[92,57,162,255]}],
    retiredProofRejected:true,replacementAdmitted:true,webglReadbacks:0,
  });
  const defaults=await evaluate(`(async()=>{
    const {createWebGL2Renderer}=await import("/lib/browser/graphics/webgl2-textures.js");
    return [{},{d3d9Fixture:true},{d3d9WindowedX8Probe:true}].map(options=>{
      const renderer=createWebGL2Renderer(new OffscreenCanvas(11,7),options);
      try {return Object.hasOwn(renderer,"probeD3D9WindowedX8");}
      finally {renderer.dispose();}
    });
  })()`);
  assert.deepEqual(defaults,[false,false,false],"Stock or partially opted renderer exposed the private probe");
  console.log(JSON.stringify({...result,defaultProbeExposed:defaults[0],partialProbeExposed:defaults.slice(1)}));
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
    } finally { await rm(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100}); }
  }
}
