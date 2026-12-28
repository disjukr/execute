// SPDX-License-Identifier: MIT
import {driveSimulation} from "./trackmania-clock.mjs";

// Only used with a local Nations Forever installation. This function
// is serialized into the page and must not capture Node or module bindings.
export function sampleSolo(canvas,rect) {
  if (window.alignCountdown) window.alignCountdown(canvas);
  const scratch=window.soloSample??=document.createElement("canvas");
  if (scratch.width!==790 || scratch.height!==503) {
    scratch.width=790;
    scratch.height=503;
  }
  const ctx=scratch.getContext("2d",{willReadFrequently:true});
  ctx.clearRect(0,0,790,503);
  ctx.drawImage(canvas,0,0,790,503);
  const rgb=ctx.getImageData(0,0,790,503).data;
  const count=(x,y,w,h,match)=>{
    let n=0;
    for (let j=y;j<y+h;++j) for (let i=x;i<x+w;++i) {
      const k=(790*j+i)*4;
      if (match(rgb[k],rgb[k+1],rgb[k+2])) n++;
    }
    return n;
  };
  const white=(r,g,b)=>r>=184 && g>=184 && b>=184;
  const black=(r,g,b)=>r<65 && g<65 && b<72;
  const green=(r,g,b)=>g>90 && g-r>55 && g-b>40;
  const orange=(r,g,b)=>r>168 && g>68 && g<212 && b<60;
  const gray=(r,g,b)=>r>40 && r<78 && Math.abs(r-b)<8 && Math.abs(g-b)<8;
  // The explanation can wrap onto another line in a saved locale.
  // Find both buttons on the dark panel before targeting the right one.
  let offlineY=0;
  if (count(417,274,140,26,white)>940 && count(204,199,380,68,gray)>19000) {
    let best=940;
    for (let y=274;y<=286;y++) {
      const score=Math.min(count(417,y,140,14,white),count(231,y,140,14,white));
      if (score>best) { best=score; offlineY=(y+7)/503; }
    }
  }
  // Compare the approach to the first turn, away from the car and HUD.
  const road=[];
  for (let y=218;y<340;y+=12) for (let x=90;x<720;x+=22) {
    if (x>300 && x<490) continue;
    const i=(y*790+x)*4;
    road.push((rgb[i]+rgb[i+1]*2+rgb[i+2])>>2);
  }
  const noneSelected=count(362,293,96,21,green)>10;
  return {
    clockStalled:window.driveClock && Atomics.load(window.driveClock,2)!==0,
    road,rect:[rect.x,rect.y,rect.width,rect.height],
    // Buttons alone can also be present in a loading overlay. Look for
    // each menu's own banner, panel and controls in client coordinates.
    offlineY,
    profile:count(214,145,362,15,green)>3500 && count(430,341,138,12,white)>960 && count(349,255,90,49,white)>1300,
    menu:count(548,31,196,14,green)>1600 && count(12,64,30,30,green)>113,
    solo:count(276,25,428,14,green)>3700 && count(12,65,34,31,white)>72 && count(15,216,26,36,(r,g,b)=>r>150 && r-g>80)>66,
    grid:count(243,204,84,11,white)>345 && count(344,204,84,11,white)>345 && count(254,305,55,9,white)>240,
    load:count(15,66,155,31,white)>3500 && count(614,317,153,31,white)>3300,
    ready:count(640,395,16,10,orange)>80,
    rivals:count(274,125,235,15,green)>2300 && (noneSelected || count(363,296,102,31,gray)>250) &&
      count(80,120,155,287,black)>42000,
    noneSelected,
    // The medal and its dark nameplate replace the sky on the grid.
    hasOpponent:count(10,10,27,19,(r,g,b)=>r>150 && g>100 && b>55)>150 &&
      count(55,6,86,15,(r,g,b)=>r<90 && g<90 && b<90)>520,
    // The game's performance prompt leaves the race HUD visible underneath.
    qualityPrompt:count(222,214,353,38,gray)>10500 && count(220,298,130,12,white)>900 &&
      count(440,298,130,12,white)>900 && count(262,265,260,10,white)>1550,
    pause:count(223,155,345,16,green)>4100 && count(230,335,135,12,white)>1000 &&
      count(430,335,130,12,white)>900 && count(223,179,345,39,gray)>10500,
    quitSelected:count(475,334,36,15,green)>12,
    confirm:count(202,220,378,32,gray)>9900 && count(233,258,142,12,white)>950 &&
      count(423,258,130,12,white)>900,
    // Exclude the units digit from speed. The car can idle at zero
    // indefinitely while other parts of the scene continue animating.
    timer:count(338,479,115,24,white),
    title:count(738,7,48,31,white),
    speed:count(727,479,37,24,white),
    // The wheels can already spin during countdown. Require at least two
    // distance digits as well before accepting the next road sample.
    distance:count(736,465,24,12,white),
    wheels:count(294,403,22,41,black)+count(475,403,22,41,black),
  };
}

// Use delivered frames to repeat the same inputs on fast and slow builds.
// The car can reach the barrier after the opening turns. Keep a separate
// interval ending before the jump so later stalls or collisions cannot
// improve the comparison.
const openingFrames=68;
const regularSteering=new Map([[11,39],[19,-39],[21,37],[27,-37],[51,37],[57,-37],[68,39],[72,-39]]);
// Sample both endpoints of a 6.4 s interval beginning 1.6 s into the race.
const fixedSteering=new Map([[7,39],[14,-39],[17,37],[23,-37],[48,39],[66,-39],[68,37],[89,-37],[93,37],[142,-37]]);
const fixedFrames=161;

export function fixedInputs() {
  return [...fixedSteering].map(([frame,key])=>({frame,timeMs:1600+40*(frame-1),key}));
}

export function frameGaps(frames) {
  const gaps=frames.slice(1).map((t,i)=>t-frames[i]).sort((a,b)=>a-b);
  const percentile=q=>gaps[Math.ceil(q*gaps.length)-1] ?? null;
  return {medianMs:percentile(0.5),p90Ms:percentile(0.9),worstMs:gaps.at(-1) ?? null};
}

// Measure copies to the driving window's canvas. Game ticks can be paced
// and the 100 ms menu probe can miss frames. Neither measures delivery.
async function measureDrive(call,duration,sleep,steer,limit,steering,restartFrame,fixed) {
  const start=await call("Runtime.evaluate",{expression:`(() => {
    const canvas=document.querySelector(".execute-window canvas");
    const ctx=canvas.getContext("2d");
    const draw=ctx.drawImage;
    const frames=[],samples=[];
    const control=${fixed} && window.driveClock;
    let adjustment=0;
    const cap=${limit ? restartFrame : 0};
    const lead=${fixed ? 3 : 0};
    const turns=new Set(${JSON.stringify(steer ? [...steering.keys()] : [])});
    const first=performance.now();
    ctx.drawImage=function(image,...args) {
      const result=draw.call(this,image,...args);
      if ((!cap || frames.length<cap) && image instanceof ImageBitmap && this.globalCompositeOperation==="copy" && canvas.isConnected) {
        const presented=performance.now()-first;
        if (control) {
          if (Atomics.load(control,2)) { window.drivePresented(String(cap)); return result; }
          const hud=window.raceHud(canvas);
          if (!frames.length) {
            if (hud.timeMs===null) return result;
            if (hud.timeMs<1600) {
              const partial=(1600-hud.timeMs)%40;
              if (partial && !adjustment) {
                Atomics.store(control,3,40+partial);
                adjustment=partial;
              }
              return result;
            }
          }
          const tick=Atomics.load(control,1);
          if (!frames.length) {
            control.fill(0,5);
            Atomics.store(control,4,tick);
          }
          samples.push({...hud,tick,presented});
        }
        frames.push(presented);
        if (turns.has(frames.length+lead)) window.drivePresented(String(frames.length+lead));
        else if (frames.length===cap) window.drivePresented(String(cap));
      }
      return result;
    };
    window.stopDriveMeter=()=>{
      const elapsedMs=cap && frames.length===cap ? frames.at(-1) : performance.now()-first;
      delete ctx.drawImage;
      delete window.stopDriveMeter;
      // Inspect the final screen only after the interval has ended.
      const qualityPrompt=(${sampleSolo.toString()})(canvas,canvas.getBoundingClientRect()).qualityPrompt;
      return {elapsedMs,frames,width:canvas.width,height:canvas.height,qualityPrompt,
        samples,adjustment,phaseMs:control && window.drivePhase,
        steeringTicks:control && Array.from(control.slice(5)),
        accepted:control && window.driveAccepted && Array.from(window.driveAccepted,
          time=>time-performance.timeOrigin-first),
        stalled:control && !!Atomics.load(control,2)};
    };
  })()`});
  if (start.exceptionDetails) throw Error(start.exceptionDetails.exception?.description);
  let end;
  try {
    await sleep(duration,undefined,{signal:limit?.signal});
  } catch (error) {
    if (!limit?.signal.aborted || error.name!=="AbortError") throw error;
  } finally {
    end=await call("Runtime.evaluate",{expression:"window.stopDriveMeter()",returnByValue:true});
  }
  if (end.exceptionDetails) throw Error(end.exceptionDetails.exception?.description);
  if (end.result.value.qualityPrompt) return {qualityPrompt:true};
  const {elapsedMs,frames,width,height}=end.result.value;
  const result={width,height,elapsedMs,frames:frames.length,fps:1000*frames.length/elapsedMs,...frameGaps(frames)};
  if (steer && frames.length>=openingFrames) {
    const span=frames[openingFrames-1]-frames[0];
    result.opening={frames:openingFrames,elapsedMs:span,fps:1000*(openingFrames-1)/span,
      ...frameGaps(frames.slice(0,openingFrames))};
  }
  if (fixed) {
    const {samples,stalled}=end.result.value;
    const sim=result.simulation=driveSimulation(samples,stalled);
    sim.adjustment=end.result.value.adjustment;
    sim.phaseMs=end.result.value.phaseMs;
    result.steeringTicks=end.result.value.steeringTicks;
    if (end.result.value.accepted) result.accepted=end.result.value.accepted;
    if (sim.rate) {
      result.elapsedMs=sim.wallMs;
      result.fps=(samples.length-1)*1000/sim.wallMs;
    }
  }
  return result;
}

// Invalid measurements still produce a failed JSON report. Browser and
// protocol failures propagate with their original error.
export class SoloDriveError extends Error {}

// Use only ordinary mouse and keyboard events. Retry only while the same
// control is visible. A slow frame can consume a click before a menu is live.
export function createSoloDriver(call,capture,report,sleep,driveMs=0,steer=false,openings,fixed=false) {
  const restartFrame=fixed ? fixedFrames : 80;
  const steering=fixed ? fixedSteering : regularSteering;
  const stages=report.stages={};
  const runs=openings && (report.openings=[]);
  let attempt=stages,limit;
  let lastClick=0,stable=0,screen,held=false,previousRoad,pauseClick;
  const key=(key,code,windowsVirtualKeyCode,down)=>call("Input.dispatchKeyEvent",{
    type:down?"rawKeyDown":"keyUp",key,code,windowsVirtualKeyCode,nativeVirtualKeyCode:windowsVirtualKeyCode,
  });
  const sent=[];
  let pending=Promise.resolve(),inputError,turnKey;
  function frame(n) {
    if (n===restartFrame) limit?.abort();
    const change=steering.get(n);
    if (!steer || !held || !change) return;
    pending=pending.then(async()=>{
      const name=Math.abs(change)===37 ? "ArrowLeft" : "ArrowRight";
      if (change>0) turnKey={name,value:change};
      await key(name,name,Math.abs(change),change>0);
      if (change<0) turnKey=undefined;
      sent.push(n);
    }).catch(error=>{ inputError??=error; });
  }
  async function tap(name,code,value) {
    await key(name,code,value,true);
    await sleep(400);
    await key(name,code,value,false);
  }
  async function pointAt([left,top,width,height],u,v) {
    const point={x:left+u*width,y:top+v*height};
    await call("Input.dispatchMouseEvent",{type:"mouseMoved",...point});
    return point;
  }
  async function click(rect,u,v) {
    const point=await pointAt(rect,u,v);
    await sleep(240);
    await call("Input.dispatchMouseEvent",{type:"mousePressed",...point,button:"left",buttons:1,clickCount:1});
    await sleep(220);
    await call("Input.dispatchMouseEvent",{type:"mouseReleased",...point,button:"left",buttons:0,clickCount:1});
  }
  function shot(name) {
    return capture(runs?.length ? name+"-"+(runs.length+1) : name);
  }
  async function record(name,ms,times=stages) {
    if (times[name]!==undefined) return;
    times[name]=ms;
    await (times===stages ? capture(name) : shot(name));
  }
  async function release() {
    await pending;
    if (held && fixed) await call("Runtime.evaluate",{
      expression:"Atomics.store(window.driveClock,4,0); Atomics.store(window.driveClock,0,0); Atomics.store(window.driveClock,3,0)",
    });
    if (held) await key("ArrowUp","ArrowUp",38,false);
    held=false;
    if (turnKey) await key(turnKey.name,turnKey.name,turnKey.value,false);
    turnKey=undefined;
    if (inputError) throw inputError;
  }
  async function interrupted() {
    await shot("quality-prompt");
    throw new SoloDriveError("A01 interrupted by the graphics quality prompt");
  }
  async function step({solo:s,ms,changed}) {
    if (!s) return;
    if (fixed && s.clockStalled) throw new SoloDriveError("A01 simulation clock stalled");
    if (s.qualityPrompt && stages.opponents) {
      await release();
      return interrupted();
    }
    if (attempt.drive) {
      // Use the in-game controls to release the race, the device, and the
      // window class. A crash during shutdown must fail this test too.
      const next=s.confirm && stages.home ? "quit" :
        s.menu && stages.returned ? "home" :
        s.grid && s.solo && stages.pause ? "returned" :
        s.pause ? "pause" :
        !stages.pause && s.timer>180 && s.title>45 ? "leave" : undefined;
      if (screen!==next) { screen=next; stable=ms; }
      if (!next || ms-stable<550 || ms-lastClick<3500) return;
      await record(next,ms);
      if (next==="pause") {
        // A motion and click received in one poll can select the previous
        // button. Wait for Quit to highlight. The game holds the old frame
        // during track teardown, so don't queue clicks over the next menu.
        if (!s.quitSelected) {
          await pointAt(s.rect,0.625,0.677);
          lastClick=ms;
          return;
        }
        if (pauseClick && ms-pauseClick<60000) return;
        await click(s.rect,0.625,0.677);
        pauseClick=ms;
      }
      else if (next==="quit") await click(s.rect,0.383,0.525);
      else await tap("Escape","Escape",27);
      lastClick=ms;
      return;
    }
    if ((stages.opponents || (fixed && stages.ready)) && s.timer>235 && s.title>60 && s.wheels>900) {
      if (!stages.opponents) throw new SoloDriveError("A01 skipped the opponent selection");
      if (!held) {
        if (fixed && s.hasOpponent) throw new SoloDriveError("A01 started with a medal opponent");
        if (fixed) report.noOpponent=true;
        // A delayed Delete may leave the previous race visible. Wait for
        // the distance counter to go back to its single starting digit.
        if (runs?.length && s.distance>3) return;
        if (fixed) {
          const result=await call("Runtime.evaluate",{
            expression:"window.drivePhase=0;window.driveClock && Atomics.store(window.driveClock,0,1)",returnByValue:true,
          });
          if (result.result?.value!==1) throw new SoloDriveError("A01 clock was not attached");
        }
        await key("ArrowUp","ArrowUp",38,true);
        held=true;
        await record("start",ms,attempt);
      } else if (!attempt.accelerating && s.speed>22 && changed>75) {
        await record("accelerating",ms,attempt);
        previousRoad=s.road;
      }
    }
    if (held) {
      if (attempt.accelerating && ms>attempt.accelerating && changed>60 && s.timer>200 &&
          s.title>50 && s.wheels>540 && s.distance>3 && s.road.filter((v,i)=>Math.abs(v-previousRoad[i])>38).length>=20) {
        await record("drive",ms,attempt);
        try {
          if (driveMs) {
            if (runs) limit=new AbortController();
            report.drive=await measureDrive(call,driveMs,sleep,steer,limit,steering,restartFrame,fixed);
            if (report.drive.qualityPrompt) await interrupted();
            await shot("driven");
            if (fixed) {
              const sim=report.drive.simulation;
              if (sim.stalled) throw new SoloDriveError("A01 simulation clock stalled");
              if (!Number.isInteger(sim.phaseMs) || sim.phaseMs<1 || sim.phaseMs>10 || sim.adjustment!==0)
                throw new SoloDriveError("A01 countdown alignment failed");
              if (!sim.rate) throw new SoloDriveError("Incomplete fixed A01 simulation at sample "+
                (sim.firstMismatch<0 ? sim.samples.length : sim.firstMismatch));
              if (sim.stopped>=0) throw new SoloDriveError("No A01 distance gain for one second at sample "+sim.stopped);
            }
          }
        } finally { limit=undefined; await release(); }
        if (steer) {
          const expected=[...steering.keys()].filter(n=>n<=report.drive.frames);
          if (sent.length!==expected.length || sent.some((n,i)=>n!==expected[i]))
            throw new SoloDriveError("Incomplete steering sequence");
          report.drive.steeringFrames=sent.splice(0);
          if (fixed && (report.drive.steeringTicks.length!==expected.length ||
              expected.some((n,i)=>report.drive.steeringTicks[i]!==report.drive.simulation.samples[n-1].tick)))
            throw new SoloDriveError("Steering was not delivered on the requested A01 tick");
          if (fixed) report.drive.inputs=report.drive.steeringFrames.map(frame=>({
            frame,timeMs:report.drive.simulation.samples[frame-1].timeMs,key:steering.get(frame),
          }));
        }
        if (runs) {
          if (report.drive.frames!==restartFrame)
            throw new SoloDriveError("Incomplete A01 start "+(runs.length+1)+". Increase --tm-drive-ms");
          const {start,accelerating,drive}=attempt;
          runs.push({start,accelerating,drive,...report.drive});
          if (runs.length<openings) {
            attempt={};
            await tap("Delete","Delete",46);
          } else {
            const rates=runs.map(r=>r.opening.fps).sort((a,b)=>a-b);
            report.medianOpeningFps=(rates[Math.floor((rates.length-1)/2)]+rates[Math.floor(rates.length/2)])/2;
          }
        }
        lastClick=ms;
      }
      return;
    }
    const name=s.rivals && stages.ready ? "opponents" :
      s.load && s.ready && stages.white && !stages.opponents ? "ready" :
      s.grid && stages.solo && !stages.ready ? "white" :
      s.solo && stages.menu && !stages.white ? "solo" :
      s.menu && stages.profile && !stages.solo ? "menu" :
      s.profile && stages.offline && !stages.menu ? "profile" :
      s.offlineY && !stages.profile ? "offline" : undefined;
    if (screen!==name) { screen=name; stable=ms; }
    if (!screen || ms-stable<400 || ms-lastClick<3000) return;
    // A delayed present can keep the full progress bar on screen even
    // after Enter. Do not queue a second Enter for the opponent menu.
    if (screen==="ready" && stages.ready && ms-lastClick<15000) return;
    // A click processed before motion can select the highlighted gold
    // opponent. Wait for the actual last row to turn green first.
    if (screen==="opponents" && !s.noneSelected) {
      await pointAt(s.rect,0.512,0.623);
      lastClick=ms;
      return;
    }
    lastClick=ms;
    await record(screen,ms);
    switch (screen) {
      case "offline": await click(s.rect,0.617,s.offlineY); break;
      case "profile": await click(s.rect,0.632,0.69); break;
      case "menu": case "solo": await click(s.rect,0.113,0.153); break;
      case "white": await click(s.rect,0.36,0.34); break;
      case "ready": await tap("Enter","Enter",13); break;
      case "opponents":
        await click(s.rect,0.512,0.623);
        await sleep(1200);
        await tap(" ","Space",32);
        break;
    }
  }
  return {step,release,frame,get complete(){return !!attempt.drive && (!runs || runs.length===openings);}};
}
