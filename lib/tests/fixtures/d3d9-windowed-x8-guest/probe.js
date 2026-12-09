import {runProcessGroup} from "/process-group.js";
import {createPrivateD3D9WindowedX8Owners} from "/graphics/d3d9-windowed-x8-owner.js";
import {reservePrivateD3D9WindowedX8Target} from "/graphics/d3d9-windowed-x8-target-reservation.js";

const check=(condition,message)=>{if (!condition) throw new Error(message);};
const equal=(actual,expected)=>JSON.stringify(actual)===JSON.stringify(expected);
const width=11,height=7;
const colors=[0x0064bde8,0x00d24d5c];
const pixels=[[100,189,232,255],[210,77,92,255]];
const targetRequest=Object.freeze({
  adapter:0,deviceType:1,adapterFormat:22,backBufferFormat:22,windowed:true,
  backBufferWidth:width,backBufferHeight:height,backBufferCount:1,behaviorFlags:0x20,
  swapEffect:1,presentationInterval:0,multiSampleType:0,multiSampleQuality:0,
  enableAutoDepthStencil:false,autoDepthStencilFormat:0,flags:0,fullScreenRefreshRate:0,
});
const info={trace:[],serials:[],presents:[],afterClear:[],beforePresent:[],lifecycle:[]};
const output=document.querySelector("#result");
const baseURL=new URL("/assets/",location.href);
const display=document.querySelector("#display");
const executable="C:\\ExecuteFixture\\owned-x8-guest.exe";
const TITLE="Owned X8 fixture";
const token=1;
let renderer,session,reservation,lease,windowEvent,resizeWatch,resizeEpoch=0,serial=0;
let lastVisiblePixel,openingEpoch,closed=false,webglReadbacks=0;

async function bytes(url) {
  const response=await fetch(url);
  if (!response.ok) throw new Error("Missing fixture input: "+new URL(url,location.href).pathname);
  return new Uint8Array(await response.arrayBuffer());
}
function currentSurface() {
  if (!windowEvent || closed || !windowEvent.canvas.isConnected) return null;
  // Read queued records as well as delivered records, so even same-size
  // resize ABA on the real authored canvas isn't a false unchanged OPEN.
  resizeEpoch+=resizeWatch.takeRecords().length;
  const {canvas,hwnd,pid,tid}=windowEvent;
  return {identity:canvas,hwnd,pid,tid,width:canvas.width,height:canvas.height,resizeEpoch};
}
function visiblePixel() {
  const surface=currentSurface();
  check(surface && surface.width===width && surface.height===height && resizeEpoch===openingEpoch,
    "fixture must keep its same real HWND at its original extent");
  return Array.from(surface.identity.getContext("2d").getImageData(width>>1,height>>1,1,1).data);
}
function onShellEvent(event) {
  if (event.kind==="surfaceOpen") {
    check(!windowEvent && event.title===TITLE && event.canvas instanceof HTMLCanvasElement &&
      event.canvas.width===width && event.canvas.height===height &&
      [event.hwnd,event.pid,event.tid].every(n=>Number.isInteger(n)&&n>0),
    "expected one legitimate authored process-group surface");
    windowEvent=event;
    resizeWatch=new MutationObserver(records=>{resizeEpoch+=records.length;});
    resizeWatch.observe(event.canvas,{attributes:true,attributeFilter:["width","height"]});
  } else if (event.kind==="surfaceClosed" && event.hwnd===windowEvent?.hwnd) {
    check(!closed && event.pid===windowEvent.pid && info.presents.length===2 && !info.targetClosed,
      "expected the original window to close after both Presents and before Release");
    closed=true;
    info.lifecycle.push("surfaceClosed");
    resizeWatch.disconnect();
  }
}

async function transfer(request) {
  try {
    const {command,hwnd,pid,tid,resource}=request;
    info.trace.push(command);
    if (command===6) {
      // Only the existing owner-bound cleanup is valid after our window closes.
      // Use the archived scope for Release without treating the closed surface as live.
      check(windowEvent && windowEvent.hwnd===hwnd && windowEvent.pid===pid && windowEvent.tid===tid &&
        resource===token && reservation && lease && closed && !info.targetClosed,
      "Release did not name the original closed window and its exact target");
      info.targetUnavailableAfterClose=currentSurface()===null && reservation.textureFor(lease)===null;
      info.rendererLiveBeforeRelease=renderer.isContextLive();
      check(info.targetUnavailableAfterClose && info.rendererLiveBeforeRelease,
        "the closed target was still available, or its renderer had already retired");
      info.targetClosed=reservation.close(lease);
      check(info.targetClosed,"fixture Release didn't revoke the target");
      reservation.retire();
      session.close();
      info.rendererClosed=!renderer.isContextLive();
      info.lifecycle.push("targetReleased");
      return 0;
    }
    const surface=currentSurface();
    check(surface?.hwnd===hwnd && surface?.pid===pid && surface?.tid===tid,
      "request must name the same authenticated authored HWND");
    if (command===1) {
      check(!reservation && !resource && request.width===width && request.height===height &&
        surface.width===width && surface.height===height,"unexpected fixture OPEN");
      openingEpoch=surface.resizeEpoch;
      const owners=createPrivateD3D9WindowedX8Owners();
      session=owners.open({displayMode:{width,height,format:22,refreshRate:0},
        limits:{maxWidth:32,maxHeight:32,maxBytes:4096}});
      check(session,"the exact private WebGL2 owner could not open");
      info.measurement=await session.verify();
      check(info.measurement?.generation===session.generation &&
        equal(info.measurement.rgba,[92,57,162,255]),"no real fenced opaque X8 observation");
      renderer=await session.takeTargetOps();
      check(renderer?.generation===info.measurement.generation,"no target lease on the measured owner");
      reservation=reservePrivateD3D9WindowedX8Target({
        renderer,owner:surface,currentRenderer:()=>renderer,currentSurface,
      });
      // This describes a private texture allocation, not the authored guest
      // shim's IMMEDIATE presentation interval or public CreateDevice policy.
      const opened=await reservation.open(targetRequest);
      check(opened.status==="opened" && opened.width===width && opened.height===height,
        "verified owner couldn't reserve the actual fixture HWND target");
      lease=opened.lease;
      info.initial=lastVisiblePixel=visiblePixel();
      return token;
    }
    check(resource===token && reservation && lease,"stale fixture target");
    const handle=reservation.textureFor(lease);
    check(handle,"the proven texture was unavailable");
    if (command===2) {
      check(info.serials.length<2 && request.color===colors[info.serials.length],
        "unexpected guest X8 Clear color");
      const before=visiblePixel();
      check(equal(before,lastVisiblePixel),"surface changed before guest Clear");
      const submitted=renderer.clear(handle,request.color);
      check(submitted>serial,"real device did not submit the guest Clear");
      serial=submitted;
      info.serials.push(serial);
      const after=visiblePixel();
      check(equal(before,after),"guest Clear published without Present");
      info.afterClear.push(after);
      return 0;
    }
    if (command===4) {
      check(typeof request.publishLegacy9==="function" && info.presents.length<2,
        "private presenter callback absent");
      const before=visiblePixel();
      check(equal(before,lastVisiblePixel),"fixture published before fenced Present");
      info.beforePresent.push(before);
      const expected=pixels[info.presents.length];
      const {bitmap,throughSerial}=await renderer.snapshotTexture2D(handle,serial);
      try {
        check(throughSerial>=serial && renderer.isContextLive() &&
          reservation.textureFor(lease)===handle && equal(visiblePixel(),before),
        "snapshot doesn't belong to the current unchanged owner/window");
        check(request.publishLegacy9(bitmap),"real guest HWND rejected the fenced bitmap");
      } finally { bitmap.close(); }
      const actual=visiblePixel();
      check(equal(actual,expected),"composited guest HWND didn't receive the real Clear color");
      info.presents.push({rgba:actual,throughSerial});
      lastVisiblePixel=actual;
      return 0;
    }
    throw new Error("Unexpected private guest graphics operation: "+command);
  } catch (error) {
    info.error=error.stack??String(error);
    return 0xc000000d;
  }
}

try {
  check(typeof WebGL2RenderingContext==="function","WebGL2 is unavailable");
  WebGL2RenderingContext.prototype.readPixels=()=>{
    webglReadbacks++;
    throw new Error("guest presentation must not read back WebGL pixels");
  };
  const [module,program,shim,...libraries]=await Promise.all([
    WebAssembly.compileStreaming(fetch(new URL("process.wasm",baseURL))),
    bytes("/owned-x8-guest.exe"),bytes("/d3d9.dll"),
    ...["kernelbase.dll","user32.dll","gdi32.dll"].map(async name=>[name,await bytes(new URL(name,baseURL))]),
  ]);
  const files={[executable]:program,"d3d9.dll":shim,...Object.fromEntries(libraries)};
  info.disabled=await runProcessGroup(module,files,executable,()=>{},
    {baseURL,display,commandLine:"#"});
  check(info.disabled===42 && !renderer,"default guest didn't reject fixture OPEN");
  let foreignCalls=0;
  info.unassociated=await runProcessGroup(module,files,executable,()=>{},
    {baseURL,display,commandLine:"#",testGraphicsTransfer:()=>{foreignCalls++;return 0xc00000bb;}});
  info.unassociatedCalls=foreignCalls;
  check(info.unassociated===42 && foreignCalls===0,"another provider enabled the X8 fixture");
  info.exit=await runProcessGroup(module,files,executable,()=>{},
    {baseURL,display,commandLine:"+",testD3D9Fixture:true,onShellEvent,testGraphicsTransfer:transfer});
  check(!info.error,info.error);
  check(info.exit===42 && closed && info.targetClosed && info.rendererClosed,"guest did not close cleanly");
  check(equal(info.lifecycle,["surfaceClosed","targetReleased"]),"wrong window/target teardown order");
  check(equal(info.trace,[1,2,4,2,4,6]) && info.presents.length===2 && info.measurement?.generation===1,
    "did not receive the exact authored guest sequence");
  info.webglReadbacks=webglReadbacks;
  check(!webglReadbacks,"WebGL readback occurred");
} catch (error) { info.error??=error.stack??String(error); }
finally {
  resizeWatch?.disconnect();
  reservation?.retire();
  session?.close();
  output.textContent=JSON.stringify(info);
}
