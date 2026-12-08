// Both actual renderer backends over the same dedicated Worker wire.
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {mkdtemp, readFile, rm} from "node:fs/promises";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {setTimeout as sleep} from "node:timers/promises";

const page = `<!doctype html><meta charset="utf-8"><body>
<script type="module">
import {connectGraphicsRenderer} from "/renderer-client.js";
window.run = (async () => {
  const result={};
  for (const backend of ["webgl2","webgpu"]) {
    const client=await connectGraphicsRenderer(new Worker("/renderer-worker.js",{type:"module"}));
    try {
      const canvas=document.createElement("canvas");
      canvas.width=2; canvas.height=2;
      document.body.append(canvas);
      const device=await client.createDevice({backend,canvas:canvas.transferControlToOffscreen()});
      const source=await device.createTexture2D({width:2,height:2,format:"rgba8unorm"});
      const target=await device.createTexture2D({width:2,height:2,format:"rgba8unorm"});
      const expected=[255,0,0,255,0,255,0,255,0,0,255,255,255,255,0,255];
      const pitched=new Uint8Array(17);
      pitched.set(expected.slice(0,8),0); pitched.set(expected.slice(8),9);
      const region={x:0,y:0,width:2,height:2};
      const serials=[];
      serials.push(await device.uploadTexture2D(source,region,{data:pitched,bytesPerRow:9}));
      serials.push(await device.copyTexture2D(source,target,region,{x:0,y:0}));
      serials.push(await device.destroyTexture(source));
      const read=[...await device.readTexture2D(target,region)];
      const serial=await device.presentTexture2D(target);
      const completed=await device.waitForSerial(serial);
      await new Promise(resolve=>requestAnimationFrame(()=>requestAnimationFrame(resolve)));
      const verify=document.createElement("canvas");
      verify.width=2; verify.height=2;
      const context=verify.getContext("2d");
      context.drawImage(canvas,0,0);
      const presented=[...context.getImageData(0,0,2,2).data];
      await device.dispose();
      const loss=(await device.lost).code;
      result[backend]={expected,read,presented,serials:[...serials,serial],completed,length:pitched.length,loss};
    } finally { client.close(); }
  }
  return result;
})();
</script>`;
const paths={"/":["text/html",page]};
for (const name of ["renderer-client.js","renderer-protocol.js","renderer-endpoint.js","renderer-worker.js",
  "contract.js","webgpu.js","webgl2-textures.js"]) {
  paths["/"+name]=["text/javascript",await readFile(new URL("../browser/graphics/"+name,import.meta.url))];
}
const server = createServer((req,res) => {
  const item = Object.hasOwn(paths, req.url) ? paths[req.url] : null;
  if (!item) { res.writeHead(404).end(); return; }
  res.writeHead(200,{"Content-Type":item[0]}).end(item[1]);
});
await new Promise(r => server.listen(0,"127.0.0.1",r));
const profile = await mkdtemp(join(tmpdir(),"execute-graphics-wire-"));
const software = process.env.EXECUTE_WEBGPU_SOFTWARE === "1";
const chrome = spawn(process.env.CHROME || "google-chrome", [
  "--headless=new", "--remote-debugging-port=0", "--no-first-run",
  "--user-data-dir=" + profile,
  ...(software ? [
    "--enable-unsafe-webgpu", "--use-angle=swiftshader", "--enable-unsafe-swiftshader",
    "--enable-features=Vulkan", "--use-vulkan=swiftshader",
  ] : []),
  "about:blank",
], {stdio:"ignore"});
let socket, launchError;
chrome.on("error", error => { launchError = error; });
try {
  let port;
  for (let i=0; i<100 && !port; i++) {
    if (launchError) throw launchError;
    if (chrome.exitCode !== null) throw new Error("Chromium exited: " + chrome.exitCode);
    try { [port] = (await readFile(join(profile,"DevToolsActivePort"),"utf8")).split("\n"); }
    catch (error) { if (error.code !== "ENOENT") throw error; }
    if (!port) await sleep(100);
  }
  assert.ok(port,"No browser debugging endpoint");
  const pages = await (await fetch(`http://127.0.0.1:${port}/json`)).json();
  socket = new WebSocket(pages.find(p => p.type === "page").webSocketDebuggerUrl);
  await new Promise((resolve,reject) => { socket.onopen=resolve; socket.onerror=reject; });
  let nextId=0;
  function cdp(method,params={}) {
    return new Promise((resolve,reject) => {
      const id=++nextId;
      const timer=setTimeout(() => reject(new Error("Graphics Worker browser test timed out")),20000);
      socket.onmessage=({data})=>{
        const reply=JSON.parse(data);
        if(reply.id!==id) return;
        clearTimeout(timer);
        const error=reply.error?.message || reply.result?.exceptionDetails?.exception?.description;
        if(error) reject(new Error(error));
        else resolve(reply.result);
      };
      socket.send(JSON.stringify({id,method,params}));
    });
  }
  await cdp("Page.navigate",{url:`http://127.0.0.1:${server.address().port}/`});
  let ready=false;
  for (let i=0; !ready && i<100; i++) {
    try {
      ready=(await cdp("Runtime.evaluate",{expression:"!!window.run",returnByValue:true})).result.value;
    } catch(error) {
      if (!/Cannot find default execution context|Execution context was destroyed/.test(error.message)) throw error;
    }
    if(!ready) await sleep(100);
  }
  assert.ok(ready,"Page did not launch the graphics Worker");
  const {result:{value:result}}=await cdp("Runtime.evaluate",{
    expression:"window.run",awaitPromise:true,returnByValue:true,
  });
  for (const family of ["webgl2","webgpu"]) {
    const run=result[family];
    assert.deepEqual(run.serials,[1,2,3,4],family+" submission order");
    assert.equal(run.completed,4,family+" completion fence");
    assert.equal(run.length,17,family+" caller buffer was detached");
    assert.deepEqual(run.read,run.expected,family+" readback");
    assert.deepEqual(run.presented,run.expected,family+" real presented canvas");
    assert.equal(run.loss,"device-lost",family+" disposed worker");
  }
  console.log("Chromium graphics Worker wire: WebGL2 and WebGPU real texture upload / copy / fenced presentation pixels passed (" +
    (software ? "SwiftShader flags" : "browser-selected adapters") + ")");
} finally {
  socket?.close();
  if (chrome.pid && chrome.exitCode === null) {
    chrome.kill();
    await new Promise(r => chrome.once("exit",r));
  }
  await new Promise(r => server.close(r));
  await rm(profile,{recursive:true,force:true});
}
