// SPDX-License-Identifier: MIT
import {mkdirSync,writeFileSync} from "node:fs";
import {join} from "node:path";
import {setTimeout as wait} from "node:timers/promises";
import {withDesktopBrowser} from "../lib/tests/desktop-browser.mjs";
import {writePulmuTraining} from "./pulmu-training.mjs";
import {windowsTestUrl} from "./windows-test-runtime.mjs";

const warmupMs=5000;

// Installed only in the disposable measurement page. A single WebGPU
// bitmap can be copied into several surfaces. Count its first successful
// delivery, ignoring snapshots of 2D canvases and desktop repaints.
export function installFrameMeter() {
  const gpu=new WeakSet(), bitmaps=new WeakSet(), times=[];
  const proto=OffscreenCanvas.prototype;
  const {getContext,transferToImageBitmap}=proto;
  proto.getContext=function(type,...args) {
    const context=getContext.call(this,type,...args);
    if (type==="webgpu" && context) gpu.add(this);
    return context;
  };
  proto.transferToImageBitmap=function(...args) {
    const bitmap=transferToImageBitmap.apply(this,args);
    if (gpu.has(this)) bitmaps.add(bitmap);
    return bitmap;
  };
  for (const {prototype:p} of [CanvasRenderingContext2D,OffscreenCanvasRenderingContext2D]) {
    const {drawImage}=p;
    p.drawImage=function(image,...args) {
      const result=drawImage.call(this,image,...args);
      if (bitmaps.delete(image)) times.push(performance.now());
      return result;
    };
  }
  window.godotFrames=times;
}

export function measurementMs({measure,play,out,port}) {
  if (measure===undefined && out===undefined) return;
  if (!play || measure===undefined) throw Error("Use --play --measure SECONDS to measure a game.");
  if (port!==undefined) throw Error("The measurement uses a private port. Omit --port.");
  if (out!==undefined && !out.trim()) throw Error("Expected a directory for --out.");
  const ms=Number(measure)*1000;
  if (!(ms>0 && Number.isFinite(ms))) throw Error("Expected a positive --measure duration in seconds.");
  return ms;
}

export function frameSummary(times,importMs,durationMs) {
  const firstFrameMs=times.find(t=>t>=importMs);
  if (firstFrameMs===undefined) throw Error("No WebGPU bitmap after the Godot import.");
  // Anchor both ends to the page clock. A late DevTools reply must
  // neither extend the interval nor discard its earliest frames.
  const startMs=firstFrameMs+warmupMs;
  const frames=times.filter(t=>t>=startMs && t<startMs+durationMs);
  const gaps=frames.slice(1).map((t,i)=>t-frames[i]).sort((a,b)=>a-b);
  const quantile=p=>gaps[Math.ceil(gaps.length*p)-1]??null;
  return {importMs,firstFrameMs,startMs,durationMs,count:frames.length,
    perSecond:1000*frames.length/durationMs,medianGapMs:quantile(0.5),p95GapMs:quantile(0.95),frames};
}

function state() {
  const status=document.querySelector("output");
  if (!status || !window.godotFrames) return;
  const {elapsed,error,exitCode}=status.dataset;
  const imported=Number(elapsed);
  return {now:performance.now(),error:error || document.querySelector("dialog[open]")?.innerText,exitCode,imported,first:window.godotFrames.find(t=>t>=imported)};
}

async function saveTrace(call,evaluate,imported,file) {
  // Let a normal game shutdown flush the per-thread breakdown. A
  // project can implement its own quit confirmation or have no caption.
  const point=await evaluate(`(() => {
    const button=document.querySelector('.execute-window:not([hidden]) .execute-caption [data-control=close]:not([hidden])');
    const r=button?.getBoundingClientRect();
    if (!r?.width || !r.height) return;
    const x=r.x+r.width/2,y=r.y+r.height/2;
    if (button.contains(document.elementFromPoint(x,y))) return {x,y};
  })()`);
  let closed=false;
  if (point) {
    for (const type of ["mouseMoved","mousePressed","mouseReleased"])
      await call("Input.dispatchMouseEvent",{type,button:"left",clickCount:1,...point});
    for (let i=0;i<100;i++) {
      await wait(200);
      const s=await evaluate("("+state+")()");
      if (s?.error || s?.imported!==imported) {
        if (!s || s.error || s.exitCode!=="0") throw Error("Godot exited with "+(s?.error??s?.exitCode));
        closed=true;
        break;
      }
    }
  }
  const snapshot=await evaluate("window.pulmuSnapshot?.() ?? ({stats:pulmuStats(),threads:pulmuThreads(),entries:pulmuFunctions()})");
  if (!closed) console.warn("Saving a live trace from the latest reports. Work since those reports may be missing.");
  writeFileSync(file,JSON.stringify({...snapshot,closed},null,2)+"\n");
  return snapshot.entries;
}

export async function measureGodot({server,entry,runtime},options,durationMs) {
  const {out}=options;
  let training;
  if (out) mkdirSync(out,{recursive:true});
  await withDesktopBrowser([server],async ({call,evaluate,until})=>{
    await call("Page.enable");
    await call("Page.addScriptToEvaluateOnNewDocument",{source:"("+installFrameMeter+")()"});
    await call("Page.navigate",{url:windowsTestUrl(server,entry,options)});
    const read=()=>evaluate("("+state+")()");
    let next=0, imported;
    const started=await until(async()=>{
      const s=await read();
      if (!s) return;
      if (s.error || (s.exitCode && s.exitCode!=="0")) throw Error(s.error??"Godot exited with "+s.exitCode);
      if (s.imported) imported??=s.imported;
      if (imported && s.imported!==imported) throw Error("The game exited before the first WebGPU frame.");
      if (s.now>=next) {
        console.log(Math.floor(s.now/1000)+" s",s.imported?"Waiting for WebGPU":"Importing Godot project");
        next=s.now+30000;
      }
      if (s.first!==undefined) return s;
    },18000);
    console.log("Project import",started.imported.toFixed(1),"ms, first bitmap",started.first.toFixed(1),"ms");
    const trace=!!options["trace-pulmu"];
    const begin=started.first+warmupMs, end=begin+durationMs;
    let current=started;
    async function running() {
      current=await read();
      if (current?.error || current?.imported!==started.imported)
        throw Error(current?.error??"The game exited before sampling finished.");
    }
    async function advance(untilMs) {
      while (current.now<untilMs) {
        await wait(Math.min(5000,untilMs-current.now));
        await running();
      }
    }
    // Keep the first snapshot in the page. A DevTools transfer of all
    // import rows can take longer than a short gameplay sample.
    let paired=false;
    if (trace && out) {
      await advance(begin);
      paired=await evaluate("!!(window.godotStart=window.pulmuSnapshot?.())");
      await running();
    }
    await advance(end);
    if (paired) {
      const after=await evaluate("window.pulmuSnapshot()");
      const before=await evaluate("window.godotStart");
      writeFileSync(join(out,"pulmu-start.json"),JSON.stringify(before)+"\n");
      writeFileSync(join(out,"pulmu-end.json"),JSON.stringify(after)+"\n");
    }
    const result=frameSummary(await evaluate("godotFrames"),started.imported,durationMs);
    console.log(result.count,"WebGPU bitmaps in",durationMs/1000,"s,",result.perSecond.toFixed(2),"per second",
      "(median gap",result.medianGapMs,"ms, p95",result.p95GapMs,"ms)");
    if (out) {
      writeFileSync(join(out,"frames.json"),JSON.stringify({
        method:options.method??"mobile",pulmu:options.pulmu!==false,trace,...result,
      },null,2)+"\n");
      const {data}=await call("Page.captureScreenshot",{format:"png"});
      writeFileSync(join(out,"window.png"),Buffer.from(data,"base64"));
      if (trace) training=await saveTrace(call,evaluate,started.imported,join(out,"pulmu.json"));
    } else if (trace) console.log(await evaluate("pulmuStats()"));
  });
  if (training) await writePulmuTraining(runtime,join(out,"aot-profile.json"),training);
}
