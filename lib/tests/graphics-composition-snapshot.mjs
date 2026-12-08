// Both actual renderer backends over the same dedicated Worker wire.
import assert from "node:assert/strict";
import {spawn} from "node:child_process";
import {mkdtemp, readFile, rm} from "node:fs/promises";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {setTimeout as sleep} from "node:timers/promises";

const page = `
<!doctype html><meta charset="utf-8"><body><canvas width="4" height="2"></canvas>
<script type="module">
import {connectGraphicsRenderer} from "/renderer-client.js";
import {createCompositionSnapshotSheet} from "/composition-snapshot.js";
const canvas=document.querySelector("canvas"), ctx=canvas.getContext("2d");
const closeCounts=new WeakMap(), closeBitmap=ImageBitmap.prototype.close;
ImageBitmap.prototype.close=function(){
  closeCounts.set(this,(closeCounts.get(this)||0)+1);
  return closeBitmap.call(this);
};
const paintCounts=[], errors=[];
const sheet=createCompositionSnapshotSheet({
  paint(bitmap) {
    ctx.fillStyle="#112233";ctx.fillRect(0,0,4,2);
    ctx.drawImage(bitmap,1,0); // The candidate appears at a composed offset.
    paintCounts.push(bitmap.width);
  },
  onError(error) { errors.push(error.message); },
});
const assert=(ok,message)=>{if(!ok) throw Error(message);};
const pixel=(x,y)=>[...ctx.getImageData(x,y,1,1).data].join();
async function frozen(device,texture,serial) {
  const frame=await device.snapshotTexture2D(texture,serial);
  assert(frame.throughSerial>=serial,"snapshot missed its producer serial");
  return frame;
}
const regions={x:0,y:0,width:2,height:2};
const red=[0,0,255,255], cyan=[255,255,0,255], blue=[255,0,0,255];
function rgba(bgra){return [bgra[2],bgra[1],bgra[0],bgra[3]].join();}
function upload(device,texture,color){
  return device.uploadTexture2D(texture,regions,{data:new Uint8Array([...color,...color,...color,...color]),bytesPerRow:8});
}
const desc={width:2,height:2,format:"bgra8unorm"};
window.run = (async()=>{
  const worker=new Worker("/snapshot-worker.js",{type:"module"});
  const client=await connectGraphicsRenderer(worker);
  try {
    const device=await client.createDevice({backend:"webgpu"});
    assert(device.textureSnapshots,"renderer did not advertise transferable images");
    let token=sheet.beginGeneration(device.device);
    const tex=await device.createTexture2D(desc);
    const r=await upload(device,tex,red);
    const oldFrame=frozen(device,tex,r);
    // The worker must capture old content before accepting the later write.
    const c=await upload(device,tex,cyan);
    const first=await oldFrame;
    assert(await sheet.publish(token,1,r,()=>first),"first snapshot did not paint");
    assert(pixel(1,0)===rgba(red) && pixel(0,0)==="17,34,51,255","old snapshot was not immutable or composited");
    const stale=await frozen(device,tex,c);
    let resume,aborted=false;
    const pending=sheet.publish(token,2,c,signal=>new Promise(resolve=>{
      resume=()=>resolve(stale);
      signal.addEventListener("abort",()=>{aborted=true;});
    }));
    // Destroy the actual device, not just a fabricated loss marker.
    const onLoss=device.lost.then(()=>sheet.invalidate(token));
    worker.postMessage({fixture:"device-destroy"});
    await onLoss;
    assert(aborted,"device loss did not cancel the pending snapshot");
    assert(pixel(1,0)===rgba(red) && !closeCounts.get(first.bitmap),"loss removed the last good picture");
    resume();
    assert(!await pending && closeCounts.get(stale.bitmap)===1,"late lost-device snapshot not closed exactly once");

    const next=await client.createDevice({backend:"webgpu"});
    assert(next.device!==device.device,"renderer reused old device token");
    const previousToken=token;
    token=sheet.beginGeneration(next.device);
    const nextTex=await next.createTexture2D(desc);
    const blueSerial=await upload(next,nextTex,blue);
    const second=await frozen(next,nextTex,blueSerial);
    const wrongDevice=await frozen(next,nextTex,blueSerial);
    assert(!await sheet.publish(token,1,blueSerial,()=>({...wrongDevice,device:device.device})),
      "sheet accepted a bitmap tagged with an obsolete renderer device");
    assert(closeCounts.get(wrongDevice.bitmap)===1 && pixel(1,0)===rgba(red),
      "different renderer token disturbed the last good bitmap");
    let started=false;
    assert(!await sheet.publish(previousToken,3,blueSerial,()=>{
      started=true; return second;
    }) && !started,"stale generation could capture into the current sheet");
    assert(await sheet.publish(token,2,blueSerial,()=>second),"replacement device did not paint");
    assert(pixel(1,0)===rgba(blue) && closeCounts.get(first.bitmap)===1,"replacement did not close the old sheet exactly once");
    assert(!await sheet.publish(token,2,blueSerial,()=>{started=true;return second;})&&!started,
      "repeated sequence requested another snapshot");
    const abortFrame=await frozen(next,nextTex,blueSerial);
    let finish;
    const pendingAbort=sheet.publish(token,3,blueSerial,signal=>new Promise(resolve=>{
      finish=()=>resolve(abortFrame);
    }));
    sheet.dispose();
    sheet.dispose();
    assert(closeCounts.get(second.bitmap)===1,"dispose did not close the ready frame exactly once");
    finish();
    assert(!await pendingAbort && closeCounts.get(abortFrame.bitmap)===1,"late aborted frame not closed exactly once");
    assert(errors.length===1 && errors[0].includes("different renderer") && paintCounts.length===2,
      "a stale or aborted sheet unexpectedly painted");
    await next.dispose();
    return {paints:paintCounts.length,closed:[first,stale,wrongDevice,second,abortFrame].map(x=>closeCounts.get(x.bitmap))};
  } finally {
    sheet.dispose();
    client.close();
  }
})();
</script>
`;
const worker=await readFile(new URL("./fixtures/dxgi-browser-surface/snapshot-worker.js",import.meta.url));
const paths={"/":["text/html",page],"/snapshot-worker.js":["text/javascript",worker]};
for (const name of ["renderer-client.js","renderer-protocol.js","renderer-endpoint.js",
  "contract.js","webgpu.js","composition-snapshot.js"]) {
  paths["/"+name]=["text/javascript",await readFile(new URL("../browser/graphics/"+name,import.meta.url))];
}
const server = createServer((req,res) => {
  const item = Object.hasOwn(paths, req.url) ? paths[req.url] : null;
  if (!item) { res.writeHead(404).end(); return; }
  res.writeHead(200,{"Content-Type":item[0]}).end(item[1]);
});
await new Promise(r => server.listen(0,"127.0.0.1",r));
const profile = await mkdtemp(join(tmpdir(),"execute-composition-snapshot-"));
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
      const timer=setTimeout(() => reject(new Error("GPU composition snapshot test timed out")),20000);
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
  assert.deepEqual(result,{paints:2,closed:[1,1,1,1,1]});
  console.log("Chromium WebGPU snapshot composition: real immutable bitmap, no CPU pixel readback, device-loss retention, stale-generation rejection and exact bitmap closure passed");
} finally {
  socket?.close();
  if (chrome.pid && chrome.exitCode === null) {
    chrome.kill();
    await new Promise(r => chrome.once("exit",r));
  }
  await new Promise(r => server.close(r));
  await rm(profile,{recursive:true,force:true});
}
