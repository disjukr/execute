// SPDX-License-Identifier: MIT
// Instrument only the private copy of the built worker scripts used by
// windows-host-exit. No profiling code runs in the distributed emulator.
import {cp, readFile, writeFile} from "node:fs/promises";
import {builtinGateLayout} from "../lib/process/builtins-pe.js";
import {join} from "node:path";

// Serialized into each process worker. Use the existing guest thread clock
// which pauses at broker requests, mapping contention and futex sleeps.
function collect(tid, access, gates) {
  const returns=new Uint32Array(gates.length);
  const names = new Map(), files = new Map();
  let last = performance.now(), previous = 0, sampled = 0;
  let modules = Object.create(null), calls = Object.create(null);
  let installs = Object.create(null), installed = 0, installMs = 0;
  function flush(force = false) {
    const now = performance.now();
    if (!force && now-last < 400) return;
    const active = access();
    const services=Object.create(null);
    for (let i=0;i<returns.length;i++) if (returns[i]) services[gates[i]]=returns[i];
    returns.fill(0);
    console.debug("Execute startup", JSON.stringify({
      tid, time:performance.timeOrigin+now, elapsed:now-last,
      active:active-previous, modules, calls, installs, installed, installMs, services,
    }));
    last = now;
    previous = active;
    modules = Object.create(null);
    calls = Object.create(null);
    installs = Object.create(null);
    installed = installMs = 0;
  }
  flush(true);
  return {
    flush,
    install({tier, starts, ms}) {
      // A single region can bind entries on several pages. Each binding
      // reports its starts, and only the first carries the elapsed time.
      const row = installs[tier] ??= { pages: 0, entries: 0, ms: 0 };
      row.pages++;
      row.entries += starts.length;
      row.ms += ms;
      installed++;
      installMs += ms;
    },
    // A completed trap leaves RIP on the RET following its two-byte gate.
    // Count observations separately from the CPU samples and broker waits.
    service(pc) {
      const index=Number(pc-0x7ff000051003n)/2;
      if (Number.isInteger(index) && index>=0 && index<returns.length) returns[index]++;
    },
    request(message, mailbox, start) {
      let op = String(message.op);
      if (op==="fileOpen") {
        const type = /\.([a-z0-9]{1,8})$/i.exec(message.path)?.[1].toLowerCase() ?? "other";
        if (!mailbox[1]) files.set(mailbox[2]>>>0,type);
        op += "."+type;
      } else if (op==="fileBeginRead" || op==="fileRead") {
        op += "."+(files.get(message.handle>>>0) ?? "unknown");
      }
      if (op==="windowRequest") op += "."+message.command;
      this.wait(op,start);
    },
    wait(op, start) {
      const entry = calls[op] ??= [0,0];
      entry[0]++;
      entry[1] += performance.now()-start;
    },
    networkWait(state,index,epoch,timeout) {
      this.flush();
      const start=performance.now();
      try { return Atomics.wait(state,index,epoch,timeout); }
      finally { this.wait("network",start); }
    },
    sample(pc, location) {
      const active = access();
      // Sample a guest PC at the end of each emulation slice. A long
      // synchronous callback can span many DLLs, so keep its time separate.
      const delta = active-sampled;
      sampled = active;
      const page = pc >> 12n;
      // lib/process/layout.h places the executable service trampolines here.
      if (page===0x7ff000051n) names.set(page,"(service gate)");
      let name = names.get(page);
      if (!name) {
        name = location(pc).split("+")[0].toLowerCase();
        if (name.startsWith("0x")) name = "(unmapped)";
        else names.set(page,name);
      }
      const key = delta>20 ? "(long slice)" : name;
      modules[key] = (modules[key] || 0) + delta;
      flush();
    },
  };
}

export async function instrumentWorkers(source, destination) {
  const assets = join(destination,"execute-runtime");
  await cp(join(source,"execute-runtime"),assets,{recursive:true});
  async function patch(file, edits) {
    const path = join(assets,file);
    let text = await readFile(path,"utf8");
    for (const [anchor, replacement] of edits) {
      if (text.split(anchor).length!==2) throw Error("Rebuild runtime before profiling "+file+" at "+anchor);
      text = text.replace(anchor,()=>replacement);
    }
    await writeFile(path,text);
  }
  await patch("process-worker.js",[
    ["const timing={", "const profile=("+collect+")(data.tid,()=>totalActive,"+JSON.stringify(builtinGateLayout().gates)+"); const timing={ profile,"],
    ["Atomics.store(mailbox,0,0);","profile.flush(); const begin=performance.now(); Atomics.store(mailbox,0,0);"],
    ["const status = mailbox[1]", "profile.request(message,mailbox,begin); const status = mailbox[1]"],
    ["audioRequest(message);","const audioStart=performance.now(); audioRequest(message);"],
    ["const status=Atomics.load(audioStatus,0);",
     "const status=Atomics.load(audioStatus,0); profile.wait('openAL',audioStart);"],
    ["Atomics.wait(data.networkState,", "profile.networkWait(data.networkState,"],
    ["\n  close();","\n  profile.flush(true); close();"],
  ]);
  await patch("run.js",[
    ["onInstall: trace ? ({ms}) => { ++installed; installMs += ms; } : undefined",
     "onInstall: event => { if (trace) { ++installed; installMs += event.ms; } options.timing?.profile?.install(event); }"],
    ["const result=step();","const result=step(); if (!result) options.timing?.profile.service(core.pc());"],
    ["readingLoader || !options.thread || !core.NtCurrentTeb", "readingLoader || !core.NtCurrentTeb"],
    ["finally { options.timing?.pause(); }",
     "finally { options.timing?.pause(); } options.timing?.profile.sample(core.pc(),location);"],
    ["const active=options.timing?.pause();",
     "const active=options.timing?.pause(); const start=performance.now();"],
    ["if (active) options.timing.resume();",
     "options.timing?.profile.wait('futex',start); if (active) options.timing.resume();"],
  ]);
  await patch("threads.js",[
    ["Atomics.wait(state,index,expected);",
     "const start=performance.now(); Atomics.wait(state,index,expected); "+
     "this.timing?.profile.wait(state===this.state ? 'mapping' : 'suspend',start);"],
  ]);
}

export function startupReport(mode, app) {
  if (!["timing","profile"].includes(mode)) throw Error("Use EXECUTE_TEST_STARTUP=timing or profile");
  const detailed = mode==="profile";
  const marks = {}, workers = [], sessions = new Map();
  let start, display;
  function mark(event) {
    const now = performance.now();
    if (event==="start") start = now;
    if (event==="display") display = now-start;
    marks[event] = Math.round(now-start);
    console.log("Startup",app,event,marks[event],"ms");
  }
  async function attach(call, id, type) {
    if (!detailed) return;
    const session = {type};
    sessions.set(id,session);
    try {
      await call("Profiler.enable",{},id);
      await call("Profiler.setSamplingInterval",{interval:5000},id);
      session.started = performance.now();
      await call("Profiler.start",{},id);
    } catch { sessions.delete(id); }
  }
  function record(msg) {
    const [prefix, payload] = msg.params.args;
    if (!detailed || prefix?.value!=="Execute startup") return;
    if (typeof payload?.value!=="string") return;
    const event = JSON.parse(payload.value);
    const session = sessions.get(msg.sessionId);
    if (session) session.tid = event.tid;
    event.time -= performance.timeOrigin+start;
    workers.push(event);
  }
  async function save(call, evaluate, path) {
    const cpu = [];
    const report = {app,mode,marks};
    if (detailed) {
      const end = performance.now();
      // A sleeping guest worker may not handle DevTools commands until
      // its wait finishes. Do not include the shutdown interval in samples.
      await Promise.race([new Promise(resolve=>setTimeout(resolve,2500).unref()),
        Promise.allSettled([...sessions].map(async ([id,session])=>{
          const {profile} = await call("Profiler.stop",{},id);
          const frames = new Map(profile.nodes.map(n=>[n.id,n.callFrame]));
          const hits = Object.create(null), wasm = Object.create(null);
          let at = session.started-start;
          for (let i=0;i<profile.samples.length;i++) {
            at += profile.timeDeltas[i]/1000;
            if (at<0 || at>(display ?? end-start)) continue;
            const frame = frames.get(profile.samples[i]);
            const name = frame.url.startsWith("wasm:") || frame.functionName.startsWith("wasm-function[") ? "Wasm" : frame.functionName || "(anonymous)";
            if (name==="Wasm") {
              // Keep runtime filenames and generated Wasm IDs, never query strings.
              const module = frame.url.split(/[?#]/)[0].split("/").pop();
              const key = (module || "(module)")+" "+frame.functionName;
              wasm[key] = (wasm[key] || 0)+1;
            }
            hits[name] = (hits[name] || 0)+1;
          }
          cpu.push({type:session.type,tid:session.tid,hits,wasm});
        }))]);
      report.cpu = cpu;
      report.sessions = sessions.size;
      report.workers = workers.filter(e=>e.time<=end-start);
      report.gpu = await Promise.race([evaluate("window.framesGPU").catch(()=>undefined),
        new Promise(resolve=>setTimeout(resolve,1000).unref())]);
    }
    await writeFile(path,JSON.stringify(report,null,2)+"\n");
  }
  return {detailed, mark, attach, record, save};
}
