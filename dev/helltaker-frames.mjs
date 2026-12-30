// SPDX-License-Identifier: MIT
import {mkdirSync,writeFileSync} from "node:fs";
import {join} from "node:path";
import {setTimeout as wait} from "node:timers/promises";
import {withDesktopBrowser} from "../lib/tests/desktop-browser.mjs";
import {framesBetween,installFrameMeter} from "./bitmap-frames.mjs";
import {windowsTestUrl} from "./windows-test-runtime.mjs";
import {captureBodyTimes,bodyTimes} from "./pulmu-body-times.mjs";
import {installGameAudioMeter} from "./game-audio-meter.mjs";

export function measurementOptions(options) {
  const {measure,port,out}=options;
  if (options.puzzle && measure===undefined) throw Error("--puzzle requires --measure SECONDS.");
  if ((measure!==undefined)===!!options["first-frame"])
    throw Error("Choose --first-frame or --measure SECONDS.");
  if (port!==undefined) throw Error("The measurement uses a private port. Omit --port.");
  if (out!==undefined && !out.trim()) throw Error("Expected a directory for --out.");
  const repeat=Number(options.repeat??1);
  if (!Number.isSafeInteger(repeat) || repeat<1) throw Error("Expected a positive integer for --repeat.");
  const durationMs=measure===undefined ? 0 : Number(measure)*1000;
  if (measure!==undefined && !(durationMs>0 && Number.isFinite(durationMs)))
    throw Error("Expected a positive --measure duration in seconds.");
  return {repeat,durationMs};
}

// Check the stock opening scene in a fixed browser viewport. Sample the
// canvas only while waiting for the prompt and for the response to Enter.
// The first screen has white dialogue over a dark background. The next
// scene adds a bright portrait in the upper half and a red speaker label.
export function openingScene(data,width,height) {
  let text=0,face=0,label=0,marker=0;
  const center=width/2;
  for (let y=0; y<height; ++y) {
    for (let x=0; x<width; ++x) {
      const i=(y*width+x)*4, r=data[i], g=data[i+1], b=data[i+2];
      const line=y/height,offset=Math.abs(x-center)/width;
      if (r>170 && g>170 && b>170) {
        if (line>0.68 && line<0.8 && offset<0.21) ++text;
        if (line<0.4 && offset<0.18) ++face;
      }
      if (r>130 && g<115 && b<125) {
        if (line>0.62 && line<0.73 && offset<0.22) ++label;
        if (line>0.79 && line<0.87 && offset<0.025) ++marker;
      }
    }
  }
  const size=width*height;
  if (text>size*0.0003 && face>size*0.01 && label>size*0.00012) return "dialogue";
  if (text>size*0.0007 && marker && !face && !label) return "prompt";
}

// Sample the visible board, including the sprites under Unity's stencil
// mask. The opening animation shows the player before the board is ready.
// Use a small neighborhood so the idle animation can move within a tile.
export function puzzlePosition(data,width,height) {
  let sprites=0,hints=0;
  const tiles=[[0.617,0.244,"start"],[0.559,0.244,"left"],[0.559,0.337,"down"]];
  const player=[0,0,0];
  for (let j=0;j<height;++j) {
    const y=j/height;
    if (y<0.20 || (y>0.49 && y<0.88) || y>0.94) continue;
    for (let i=Math.floor(width*0.28);i<width*0.72;++i) {
      const x=i/width,offset=(j*width+i)*4;
      const r=data[offset],g=data[offset+1],b=data[offset+2];
      if (g>190 && b>179) {
        if (y>0.88) ++hints;
        if (x>0.415 && x<0.532 && y>0.27 && y<0.482) ++sprites;
      }
      if (r>=205 && r-g>36 && g>=136 && g<200 && b>=109 && b<g) {
        for (let k=0;k<tiles.length;++k)
          if (Math.abs(x-tiles[k][0])<0.024 && Math.abs(y-tiles[k][1])<0.038) ++player[k];
      }
    }
  }
  const size=width*height;
  if (sprites<size*0.0007 || hints<size*0.0007) return;
  const tile=player.findIndex(n=>n>size*0.00028);
  if (tile>=0) return tiles[tile][2];
}

// Keep input timestamps on the same clock as gameFrames without a CDP
// round trip on either side of a key press. The tile scan confirms a
// result after the hold and settle interval, not its first visible frame.
export function installPuzzleKeys() {
  window.puzzleKeys=[];
  for (const type of ["keydown","keyup"])
    window.addEventListener(type,e=>{
      if ((e.code==="ArrowLeft" || e.code==="ArrowDown") && !e.repeat)
        window.puzzleKeys.push({type,code:e.code,ms:performance.now(),count:window.gameFrames.length});
    },true);
}

export function movementTimes(result,keys,frames) {
  const times={};
  let previous=result.boardFrame;
  for (const [i,name] of ["left","down"].entries()) {
    const press=keys[2*i],release=keys[2*i+1];
    const code=i?"ArrowDown":"ArrowLeft",confirmed=result[name+"Frame"];
    if (press?.type!=="keydown" || release?.type!=="keyup" || press.code!==code || release.code!==code ||
        !(previous<=press.count && press.count<=release.count && release.count<=confirmed &&
          confirmed<=frames.length && frames[press.count-1]<=press.ms && press.ms<=release.ms &&
          press.ms<=frames[confirmed-1]))
      throw Error("Missing or out-of-order puzzle input for "+code);
    times[name+"InputMs"]=press.ms;
    times[name+"InputFrame"]=press.count;
    times[name+"ReleaseMs"]=release.ms;
    times[name+"ReleaseFrame"]=release.count;
    times[name+"NextFrameMs"]=frames[press.count];
    previous=confirmed;
  }
  return times;
}

function state(scan) {
  const status=document.querySelector("output"),frames=window.gameFrames;
  if (!status || !frames) return;
  const canvas=document.querySelector(".execute-window:not([hidden]) canvas");
  const {error,exitCode}=status.dataset;
  const s={now:performance.now(),error:error || document.querySelector("dialog[open]")?.innerText,
    exitCode,first:frames[0],latest:frames.at(-1),count:frames.length,window:!!canvas?.width};
  if (scan && frames.length && canvas?.width && window.checkedFrame!==frames.length) {
    const ctx=window.sampleCanvas??=new OffscreenCanvas(632,403).getContext("2d",{willReadFrequently:true});
    const {width,height}=ctx.canvas;
    ctx.drawImage(canvas,0,0,width,height);
    const classify=scan==="board" ? window.puzzlePosition : window.openingScene;
    s.scene=classify(ctx.getImageData(0,0,width,height).data,width,height);
    window.checkedFrame=frames.length;
  }
  return s;
}

export async function measureHelltaker({server,entry},options,{durationMs,repeat}) {
  const {out}=options;
  const reports=[];
  const json=(dir,file,data)=>writeFileSync(join(dir,file),JSON.stringify(data,null,2)+"\n");
  if (out) mkdirSync(out,{recursive:true});
  await withDesktopBrowser([server],async ({call,evaluate,until})=>{
    await call("Page.enable");
    await options.study?.install(call);
    if (options.recording) await options.recording.install(call);
    if (out && options["trace-pulmu"]) await call("Page.addScriptToEvaluateOnNewDocument",{
      source:"("+installGameAudioMeter+")()",
    });
    await call("Page.addScriptToEvaluateOnNewDocument",{
      source:"("+installFrameMeter+")('gameFrames');window.openingScene="+openingScene+
        ";window.puzzlePosition="+puzzlePosition+";"+(options.puzzle?"("+installPuzzleKeys+")()":""),
    });
    const url=windowsTestUrl(server,entry,options);
    for (let i=1; i<=repeat; ++i) {
      const dir=out && (repeat>1 ? join(out,"run-"+i) : out);
      if (dir) mkdirSync(dir,{recursive:true});
      // Complete worker snapshots arrive at different times. Keep
      // cumulative waits at the scene boundaries so puzzle movement
      // and the later frame-rate sample do not enter startup totals.
      const milestones=[];
      let boardSamples;
      async function sampleWorkers(scene,ms) {
        // Sample the compiler queue and live CPU counters in one turn. The
        // per-entry breakdown below can be a few worker messages behind.
        const snapshot=await evaluate(`({capturedMs:performance.now(),stats:pulmuStats(),audio:gameAudio(),
          threads:pulmuThreads().map(({thread,cpuMs,hostWaits,usage,transfers})=>
            ({thread,cpuMs,hostWaits,baselines:usage?.baselines,transfers}))})`);
        milestones.push({scene,ms,...snapshot});
        if (scene==="board") {
          const start=await evaluate("(s=>({stats:s.stats,threads:s.threads,samples:("+captureBodyTimes+")(s)}))(pulmuSnapshot())");
          boardSamples=start.samples;
          json(dir,"pulmu-start.json",{stats:start.stats,threads:start.threads});
          json(dir,"pulmu-start-costs.json",bodyTimes(boardSamples));
        }
      }
      const tracing=dir && options["trace-pulmu"];
      const shot=async name=>{
        if (!dir) return;
        const {data}=await call("Page.captureScreenshot",{format:"png"});
        writeFileSync(join(dir,name+".png"),Buffer.from(data,"base64"));
      };
      if (i>1) {
        await call("Page.navigate",{url:"about:blank"});
        await until(()=>evaluate("location.href==='about:blank'"));
        options.beforeRepeat?.(i);
      }
      console.log("Launch",i,"of",repeat);
      await call("Page.navigate",{url});
      let windowMs,progress=0;
      async function read(scan) {
        const s=await evaluate("("+state+")("+JSON.stringify(scan)+")");
        if (!s) return;
        if (s.error || s.exitCode!==undefined) throw Error(s.error??"Helltaker exited with "+s.exitCode);
        if (s.window && windowMs===undefined) {
          windowMs=s.now;
          console.log("Window",Math.round(windowMs),"ms");
        }
        if (s.now>progress+30000) {
          progress=s.now;
          console.log(Math.floor(s.now/1000)+" s,",s.count,"bitmaps");
        }
        return s;
      }
      async function press(key,code,held,frames) {
        const input={key,code:key,windowsVirtualKeyCode:code,nativeVirtualKeyCode:code};
        const before=await read(false);
        const waitFrames=n=>until(async()=>((await read(false))?.count??0)>=before.count+n,1200);
        await call("Input.dispatchKeyEvent",{type:"keyDown",...input});
        try { await waitFrames(held); }
        finally { await call("Input.dispatchKeyEvent",{type:"keyUp",...input}); }
        if (frames>held) await waitFrames(frames);
        return before.count;
      }
      async function milestone(name,after) {
        return until(async()=>{
          const s=await read(name!=="frame");
          if (!s) return;
          if (name==="frame" ? s.first!==undefined : s.scene===name) return s;
          if (after!==undefined && s.count-after>120)
            throw Error("Enter did not advance the opening dialogue in 120 more frames.");
        },18000);
      }
      try {
        const first=await milestone("frame");
        console.log("First WebGPU bitmap",Math.round(first.first),"ms");
        const result={run:i,windowMs,firstFrameMs:first.first};
        if (options.recording) result.recording=true;
        if (tracing) await sampleWorkers("frame",result.firstFrameMs);
        if (durationMs) {
          const prompt=await milestone("prompt");
          result.promptMs=prompt.latest;
          if (tracing) await sampleWorkers("prompt",result.promptMs);
          console.log("Enter prompt",Math.round(prompt.latest),"ms");
          // The prompt starts fading in before the input handler is ready.
          // Wait in presented frames so even a slow guest sees the key held.
          await until(async()=>((await read(false))?.count??0)>=prompt.count+8,1200);
          await shot("prompt");
          result.enterMs=await evaluate("performance.now()");
          let scene=await milestone("dialogue",await press("Enter",13,3,3));
          result.dialogueMs=scene.latest;
          if (tracing) await sampleWorkers("dialogue",result.dialogueMs);
          console.log("First dialogue",Math.round(scene.latest),"ms");
          if (options.puzzle) {
            scene=await until(async()=>{
              const board=await read("board");
              if (board?.scene==="start") return board;
              await press("Enter",13,3,17);
            },30);
            result.boardMs=scene.latest;
            result.boardFrame=scene.count;
            await options.study?.stage(call,"board");
            if (tracing) await sampleWorkers("board",result.boardMs);
            console.log("First puzzle",Math.round(scene.latest),"ms");
            await shot("board");
            // The starting tile can be visible while Unity is still taking
            // over input from the dialogue. Keep the timestamp of its reveal.
            await until(async()=>((await read(false))?.count??0)>=scene.count+8,1200);
            for (const [key,code,target] of [["ArrowLeft",37,"left"],["ArrowDown",40,"down"]]) {
              await press(key,code,2,10);
              scene=await until(async()=>{
                const board=await read("board");
                if (board?.scene===target) return board;
              });
              result[target+"Ms"]=scene.latest;
              result[target+"Frame"]=scene.count;
              console.log("Verified",key,Math.round(scene.latest),"ms");
            }
          }
          const end=scene.latest+durationMs;
          let s=scene;
          while (s.now<end) {
            await wait(Math.min(1000,end-s.now));
            s=await read(false);
            if (!s) throw Error("Lost the guest window during measurement.");
          }
          const [frames,keys]=await evaluate("[gameFrames,window.puzzleKeys]");
          if (options.puzzle) Object.assign(result,movementTimes(result,keys,frames));
          Object.assign(result,framesBetween(frames,scene.latest,durationMs));
          console.log(result.count,"WebGPU bitmaps in",durationMs/1000,"s,",result.perSecond.toFixed(2),
            "per second, median gap",result.medianGapMs,"ms, p95",result.p95GapMs,"ms");
        }
        reports.push(result);
        if (dir) {
          json(dir,"frames.json",result);
          await shot("window");
          if (tracing) {
            const snapshot=await evaluate("pulmuSnapshot()");
            json(dir,"pulmu.json",{...snapshot,milestones,audio:await evaluate("gameAudio()")});
            if (boardSamples) json(dir,"pulmu-board-costs.json",bodyTimes(captureBodyTimes(snapshot),boardSamples));
          }
          await options.study?.save(call,dir);
          if (options.recording) await options.recording.save(call,dir);
        }
      } catch (error) {
        await shot("failure").catch(()=>{});
        throw error;
      }
    }
  });
  if (out && repeat>1) json(out,"runs.json",reports);
  return reports;
}
