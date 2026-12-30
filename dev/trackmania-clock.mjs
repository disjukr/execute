// SPDX-License-Identifier: MIT
// These functions are serialized by graphics-targets for one local run.
// They have no dependencies outside the worker or the test page.

// Install in the test server's copy of process-services.js. The normal
// launcher and both CPU builds retain exactly the same clock code.
export function installDriveClock(channel,transitions=0,views=false) {
  const create=createFrameClock, read=frameClockTime, update=updateFrameClock;
  const fixed=-2, limitMs=8000;
  createFrameClock=function(budget) {
    const clock=create(budget);
    const control=clock.driveControl=new Int32Array(new SharedArrayBuffer(4*(5+transitions)));
    const view=views ? new Uint32Array(new SharedArrayBuffer(4*21)) : undefined;
    if (view) {
      Atomics.store(view,0,-1);
      clock.driveView=view;
    }
    const accepted=clock.driveAccepted=new Float64Array(new SharedArrayBuffer(8*transitions));
    postMessage({kind:channel,control,view,accepted});
    return clock;
  };
  frameClockTime=function(clock,now) {
    // A test that requires the guest clock to run between presents
    // must fail rather than leave the movie, input or shutdown stuck.
    const {sequence,anchors,driveControl:control}=clock;
    for (;;) {
      const version=Atomics.load(sequence,0);
      if (version&1) continue;
      if (sequence[1]!==fixed) {
        const t=read(clock,now);
        if (version===Atomics.load(sequence,0)) return t;
        continue;
      }
      const wall=anchors[0],guest=anchors[1];
      if (version!==Atomics.load(sequence,0)) continue;
      const late=now-wall-limitMs;
      if (late<=0) return guest;
      Atomics.store(control,2,1);
      return guest+late;
    }
  };
  updateFrameClock=function(clock,now,active) {
    const {sequence,anchors,budget,driveControl:control}=clock;
    if (!active || !Atomics.load(control,0) || Atomics.load(control,2))
      return update(clock,now,active);
    // First align with the ordinary paced clock. During countdown the
    // page may request one partial step to align the race HUD.
    const next=frameClockTime(clock,now);
    const step=Atomics.exchange(control,3,0) || budget;
    const guest=sequence[1]===fixed ? next+step : Math.ceil(next);
    Atomics.add(sequence,0,1);
    anchors[0]=now;
    anchors[1]=guest;
    sequence[1]=fixed;
    Atomics.add(sequence,0,1);
    Atomics.add(control,1,1);
  };
}

export function receiveDriveClock(channel,readHud) {
  let scratch;
  window.raceHud=canvas=>{
    if (!scratch) {
      const strip=document.createElement("canvas");
      strip.width=1264;
      strip.height=64;
      scratch=strip.getContext("2d",{willReadFrequently:true});
    }
    const height=64*canvas.height/805;
    scratch.drawImage(canvas,0,canvas.height-height,canvas.width,height,0,0,1264,64);
    const data=scratch.getImageData(0,0,1264,64).data;
    return readHud((x,y)=>{
      const i=((y-741)*1264+x)*4;
      return Math.min(data[i],data[i+1],data[i+2])>=165;
    });
  };
  // The HUD rounds to 10 ms. A rounded countdown alone leaves the
  // steering phase ambiguous by up to a physics tick. Add one ms
  // every third present until the display advances by an extra 10 ms,
  // then align that boundary to the 40 ms grid before the car moves.
  let calibrating=false;
  window.alignCountdown=canvas=>{
    const control=window.driveClock;
    if (!control || Atomics.load(control,0)!==1 || calibrating) return;
    calibrating=true;
    window.drivePhase=0;
    const ctx=canvas.getContext("2d"),draw=ctx.drawImage;
    const start=Atomics.load(control,1);
    let baseline,step=0,sent;
    function finish(phase) {
      window.drivePhase=phase;
      calibrating=false;
      delete ctx.drawImage;
      Atomics.store(control,0,2);
    }
    ctx.drawImage=function(image,...args) {
      const result=draw.call(this,image,...args);
      if (image instanceof ImageBitmap && this.globalCompositeOperation==="copy" && canvas.isConnected) {
        const tick=Atomics.load(control,1)-start;
        const {timeMs}=window.raceHud(canvas);
        if (timeMs!==null && tick>=3) {
          baseline??=timeMs-40*tick;
          const extra=timeMs-40*tick-baseline;
          if (timeMs>=0 || tick<sent || (extra!==0 && extra!==10)) finish(-1);
          else if (extra===10) {
            const correction=(-timeMs)%40;
            if (correction) Atomics.store(control,3,40+correction);
            finish(step);
          } else if (sent===undefined || tick>=sent+3) {
            if (step===10) finish(-1);
            else {
              Atomics.store(control,3,41);
              step++;
              sent=tick;
            }
          }
        }
      }
      return result;
    };
  };
  // SharedArrayBuffer must travel over the dedicated worker's own
  // message port. A BroadcastChannel can span agent clusters.
  window.Worker=class extends Worker {
    constructor(...args) {
      super(...args);
      if (new URL(args[0],document.baseURI).pathname.endsWith("/server-worker.js")) {
        const receive=event=>{
          if (event.data?.kind!==channel) return;
          event.stopImmediatePropagation();
          this.removeEventListener("message",receive,true);
          window.driveClock=event.data.control;
          window.driveAccepted=event.data.accepted;
          if (event.data.view) {
            const words=event.data.view, read=window.raceHud;
            window.raceHud=canvas=>{
              const hud=read(canvas),tick=Atomics.load(window.driveClock,1);
              if (Atomics.load(words,0)===tick) {
                const [draws,perspective,count,next,...bits]=Array.from(words.slice(1));
                if (Atomics.load(words,0)===tick)
                  hud.view={draws,perspective,count,next,bits:count>next?bits:undefined};
              }
              return hud;
            };
          }
        };
        this.addEventListener("message",receive,true);
      }
    }
  };
}

// Serialized only for diagnostic runs. Take the most frequent view
// matrix used for perspective geometry before each successful Present.
// Draw buffers can be transferred, so retain the 16 words immediately.
export function createViewRecorder(clock) {
  const buffer=clock?.driveView, control=clock?.driveControl;
  const views=[];
  let draws=0,perspective=0;
  return q=>{
    if (!buffer || !Atomics.load(control,0)) return;
    if (q.command===23) {
      ++draws;
      // lib/wine/d3d9/d3d9-fixed.h, struct fixed_draw. Ignore the HUD,
      // pretransformed vertices and orthographic render targets.
      const bytes=q.bytes;
      if (bytes?.byteLength!==476*4 || bytes.byteOffset%4) return;
      const words=new Uint32Array(bytes.buffer,bytes.byteOffset,80);
      if ((words[2]&0x400e)!==2 || (words[79]&0x7fffffff) || !(words[75]&0x7fffffff)) return;
      ++perspective;
      for (const v of views) {
        let i=0;
        while (i<16 && v.bits[i]===words[48+i]) ++i;
        if (i===16) { ++v.count; return; }
      }
      views.push({bits:words.slice(48,64),count:1});
    } else if (q.command===4) {
      // The window copies the image before the present call returns
      // and advances the guest clock. Publish against the old tick.
      const tick=Atomics.load(control,1);
      views.sort((a,b)=>b.count-a.count);
      const best=views[0];
      Atomics.store(buffer,0,-1);
      buffer[1]=draws;
      buffer[2]=perspective;
      buffer[3]=best?.count??0;
      buffer[4]=views[1]?.count??0;
      if (best) buffer.set(best.bits,5);
      Atomics.store(buffer,0,tick);
      draws=perspective=views.length=0;
    }
  };
}

// Timed runs keep detailed tracing off. Send one receipt per installed
// loop so a missed or partial promotion is visible in the same report.
export function reportLoopInstall(source,channel) {
  const installs=source.match(/if \(!this\.#installJoin\(a, b, one, two, chunks, \[head\], result\.module, result\.wasmBytes, origin, \[\], true(?:, layout(?:, proposal)?)?\)\) return;/g);
  if (!installs) return; // A baseline-only build.
  if (installs.length!==1) throw Error("Ambiguous call loop installation");
  const [target]=installs;
  return source.replace(target,()=>target+`
      const notice = new BroadcastChannel(${JSON.stringify(channel)});
      const receipt = {head:head.toString(16),bytes:result.wasmBytes};
      ${target.includes(", proposal")?`if (proposal?.shape) {
        receipt.closed = proposal.shape.closed;
        receipt.spine = proposal.shape.spine;
        receipt.blocks = proposal.shape.blocks.length;
        if (proposal.selection) {
          const {reason,tried,applied} = proposal.selection;
          receipt.reason = reason;
          receipt.tried = tried;
          receipt.applied = applied;
        }
      }`:""}
      notice.postMessage(receipt);
      notice.close();`);
}

export function receiveLoopInstalls(channel) {
  const notices=new BroadcastChannel(channel);
  window.installedLoops=[];
  notices.onmessage=({data})=>window.installedLoops.push({...data,ms:Math.round(performance.now())});
}

export function attachViewRecorder(source) {
  const clock="const presenting=frameClock && new Map();";
  const draw="return renderer9.transfer(q);";
  if (source.split(clock).length!==2 || source.split(draw).length!==2)
    throw Error("Missing or ambiguous A01 view hook");
  return source.replace(clock,()=>clock+"\n  const recordView=("+createViewRecorder.toString()+")(frameClock);")
    .replace(draw,()=>"recordView(q);\n    "+draw);
}

// The racing HUD uses segmented digits. Return null on an ambiguous
// cell. Never guess a missing digit from the preceding physical state.
export function readRaceHud(white) {
  const digits=[63,6,91,79,102,109,125,7,127,111];
  function digit(x,small=false) {
    const dx=small ? 3.3 : 8.7;
    const [a,b,c,d,e]=small ? [747,750,753,756,759] : [769,775,783,791,798];
    function light(cx,y) {
      const radius=small ? 1 : 2;
      for (let i=-radius;i<=radius;++i)
        if (white(Math.round(cx)+i,y)) return 1;
      return 0;
    }
    const mask=light(x,a) | light(x+dx,b)<<1 | light(x+dx,d)<<2 | light(x,e)<<3 |
      light(x-dx,d)<<4 | light(x-dx,b)<<5 | light(x,c)<<6;
    if (!(mask&~6) && light(x+2,b) && light(x+2,d)) return 1;
    return mask===0 ? undefined : digits.indexOf(mask);
  }
  function number(cells,pad) {
    let value;
    for (const d of cells) {
      if (d===undefined && value===undefined && !pad) continue;
      if (d===undefined || d<0) return null;
      value=(value??0)*10+d;
    }
    return value??null;
  }
  const negative=white(550,783) && white(552,783);
  const timer=number([563.5,602,630,669.5,698].map(x=>digit(x+(negative?10:0))),true);
  const speed=number([1181,1209.5,1238].map(x=>digit(x)));
  const distance=number([1200.8,1212.1,1223.3].map(x=>digit(x,true)));
  const timeMs=timer===null ? null : (negative?-1:1)*(60000*Math.floor(timer/10000)+timer%10000*10);
  return {timeMs,speed,distance};
}

// Validate independently of the driver so comparison tools can also
// reject incomplete or stale reports. The tick sequence may start on
// different countdown frames. The HUD timer must agree on every copy.
export function driveSimulation(samples,stalled) {
  const firstMismatch=samples.findIndex((s,i)=>
    s.timeMs!==1600+i*40 || s.tick!==samples[0].tick+i ||
    !Number.isSafeInteger(s.tick) || !Number.isFinite(s.presented) ||
    !Number.isSafeInteger(s.speed) || !Number.isSafeInteger(s.distance) ||
    s.speed<0 || s.distance<0 || (i>0 && s.presented<=samples[i-1].presented));
  const result={stepMs:40,samples,stalled,firstMismatch};
  if (samples.length!==161 || firstMismatch!==-1 || stalled!==false) return result;
  const wallMs=samples.at(-1).presented-samples[0].presented;
  const simulationMs=samples.at(-1).timeMs-samples[0].timeMs;
  // Retain a valid clock trace after a collision, but do not give credit
  // for cheap frames against a wall. Check every sliding second.
  const stopped=samples.findIndex((s,i)=>i>=25 && s.distance<=samples[i-25].distance);
  return {...result,simulationMs,wallMs,rate:simulationMs/wallMs,stopped};
}

// Let the real page send key events a few frames early. Dispatch them
// after the server advances the simulation clock and before it resumes
// the presenting thread. A late key must invalidate the whole drive.
export function createDriveKeys(control,inputs,deliver,times) {
  const queue=[];
  let base=0,next=0,delivering;
  function synchronize() {
    const start=Atomics.load(control,4);
    if (start!==base) {
      base=start;
      next=0;
      queue.length=0;
    }
    return base;
  }
  function fail() { Atomics.store(control,5,-1); }
  function key(event) {
    if (!synchronize() || (event.vk!==37 && event.vk!==39)) return deliver(event);
    const input=inputs[next];
    const value=event.flags&2 ? -event.vk : event.vk;
    if (!input || value!==input.key) return fail();
    const tick=base+input.frame-1;
    if (tick<=Atomics.load(control,1)) return fail();
    queue.push({event,tick,slot:5+next++});
  }
  function present() {
    if (!synchronize()) return;
    const tick=Atomics.load(control,1);
    if (!queue.length || tick<queue[0].tick) return;
    const entry=queue.shift();
    if (tick!==entry.tick) return fail();
    delivering=entry.event;
    deliver(entry.event);
    if (delivering) fail();
    else if (Atomics.load(control,5)!==-1) {
      // Publish the timestamp before the tick. The test page converts
      // both clocks to the same monotonic timeline after the drive.
      if (times) times[entry.slot-5]=performance.timeOrigin+performance.now();
      Atomics.store(control,entry.slot,tick);
    }
    delivering=undefined;
  }
  function accepted(event) {
    if (delivering===event) delivering=undefined;
  }
  return {key,present,accepted};
}

// Apply to the in-memory copy only. Require unique hooks in both CPU
// builds and observe successful keyboard delivery on the normal path.
export function scheduleDriveKeys(source,inputs) {
  function edit(from,to) {
    if (source.split(from).length!==2) throw Error("Missing or ambiguous A01 input hook "+from);
    source=source.replace(from,()=>to);
  }
  const create="const clickFocus=createClickFocus(event=>{";
  const update="const rate=updateFrameClock(frameClock,performance.now(),active);";
  edit("clickFocus.key(event);","driveKeys.key(event);");
  edit(create,"const driveKeys=("+createDriveKeys.toString()+")(frameClock.driveControl,"+
    JSON.stringify(inputs)+",event=>clickFocus.key(event),frameClock.driveAccepted);\n  "+create);
  edit("directKeyboard(event);","directKeyboard(event); driveKeys.accepted(event);");
  edit(update,update+"\n    if (active) driveKeys.present();");
  return source;
}
