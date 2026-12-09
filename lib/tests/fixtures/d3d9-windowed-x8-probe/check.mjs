import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {mkdtemp,readFile,rm} from "node:fs/promises";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {setTimeout as sleep} from "node:timers/promises";

const profile=await mkdtemp(join(tmpdir(),"execute-x8-probe-"));
const dir=import.meta.dirname;
const routes={
  "/":[join(dir,"probe.html"),"text/html"],
  "/probe-worker.js":[join(dir,"probe-worker.js"),"text/javascript"],
};
for (const file of ["contract.js","d3d9-windowed-x8.js","webgl2-textures.js"])
  routes["/graphics/"+file]=[join(dir,"../../../browser/graphics",file),"text/javascript"];
const server=createServer(async(req,res)=>{
  const entry=Object.hasOwn(routes,req.url) && routes[req.url];
  if (!entry) { res.writeHead(404).end(); return; }
  try { res.writeHead(200,{"Content-Type":entry[1]}).end(await readFile(entry[0])); }
  catch (error) { res.destroy(error); }
});
await new Promise(resolve=>server.listen(0,"127.0.0.1",resolve));
const chrome=spawn(process.env.CHROME??"google-chrome",[
  "--headless=new","--remote-debugging-port=0","--no-first-run",
  "--use-angle=swiftshader","--enable-unsafe-swiftshader","--user-data-dir="+profile,
  `http://127.0.0.1:${server.address().port}/`,
],{stdio:["ignore","ignore","pipe"]});
let socket,launchError,stderr="";
chrome.on("error",error=>{launchError=error;});
chrome.stderr.on("data",data=>{stderr=(stderr+data).slice(-8192);});
async function poll(fn,timeout=12000) {
  const end=Date.now()+timeout;
  do {
    if (launchError) throw launchError;
    if (chrome.exitCode!==null || chrome.signalCode!==null) throw new Error(`Chromium exited ${chrome.exitCode ?? chrome.signalCode}\n${stderr}`);
    const result=await fn();
    if (result) return result;
    await sleep(45);
  } while (Date.now()<end);
  throw new Error(`Chromium fixture timed out\n${stderr}`);
}
try {
  const port=await poll(async()=>{
    try { return (await readFile(join(profile,"DevToolsActivePort"),"utf8")).split("\n")[0]; }
    catch (error) { if (error.code!=="ENOENT") throw error; }
  });
  const page=await poll(async()=>{
    const targets=await (await fetch(`http://127.0.0.1:${port}/json`)).json();
    return targets.find(target=>target.type==="page" && target.url.endsWith("/"));
  });
  socket=new WebSocket(page.webSocketDebuggerUrl);
  await new Promise((resolve,reject)=>{socket.onopen=resolve;socket.onerror=reject;});
  let id=0;
  const result=await poll(()=>new Promise((resolve,reject)=>{
    const expected=++id;
    const timeout=setTimeout(()=>reject(new Error("No browser response")),3000);
    socket.onmessage=({data})=>{
      const reply=JSON.parse(data);
      if (reply.id!==expected) return;
      clearTimeout(timeout);
      if (reply.error || reply.result?.exceptionDetails) reject(new Error(JSON.stringify(reply)));
      else resolve(reply.result.result.value);
    };
    socket.send(JSON.stringify({id:expected,method:"Runtime.evaluate",
      params:{expression:"window.result",returnByValue:true}}));
  }));
  assert.equal(result.error,undefined,result.error);
  assert.deepEqual(result,{rgba:[92,57,162,255],positiveGenerations:[1,2],stockProbe:false,nonOptedProbe:false,
    missingProfileProbe:false,noWebGLFallback:false,liveResourcesRejected:true,inFlightRejected:true,
    earlyAndPendingLossRejected:true,staleGenerationRejected:true,glReadbacks:0});
  console.log(JSON.stringify(result));
} finally {
  socket?.close();
  server.closeAllConnections();
  await new Promise(resolve=>server.close(resolve));
  if (chrome.exitCode===null && chrome.signalCode===null && !launchError) {
    const exit=new Promise(resolve=>chrome.once("exit",resolve));
    chrome.kill("SIGTERM");
    await exit;
  }
  await rm(profile,{recursive:true,force:true});
}
