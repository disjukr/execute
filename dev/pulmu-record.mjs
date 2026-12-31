// SPDX-License-Identifier: MIT
import {randomUUID} from "node:crypto";
import {readFileSync, mkdirSync, writeFileSync} from "node:fs";
import {join} from "node:path";
import {recordSlice} from "../pulmu/bench/record.mjs";

// Inlined only into the selected test server's in-memory runner. A recording
// consumes part of the existing instruction budget. Never run the prefix twice.
function recordProcess(name, image, compiler, execution, space, maximum, images, tid, control, spacing, pages, stride) {
  if (!control) throw Error("Missing recording control");
  const stages = ["","unity","loading","driving"];
  // A shared cap bounds both work and memory, even with many guest
  // threads. Forward directly to the parent. A broadcast would queue
  // the same guest pages in all the other workers, including blocked ones.
  function submit(stage, sample) {
    const service = sample.parts.length === 2;
    if (!service && sample.parts[0].retired < 256) return;
    const slot = stage * 3 - 1 + Number(service);
    if (Atomics.add(control,slot,1) < (service ? 4 : 16))
      postMessage({kind:name,sample});
  }
  const session = {};
  let current = 0, position = 0n, due = 0n, next = 0, ranges = [], pending;
  function selected(pc) {
    return ranges.find(row => pc >= row.base && pc < row.end &&
      (!pages.length || pages.includes(Number((pc-row.base)>>12n))));
  }
  function charge(retired) {
    position += retired;
    return retired;
  }
  return function run(machine, frame, budget, compat, advanced, epoch) {
    // Use the same scheduling boundary as the uninstrumented worker.
    // Recordings from older builds only have the exact-budget API.
    const resume = compat && machine.runQuantum ? machine.runQuantum : machine.run;
    const stage = Atomics.load(control,0);
    if (current !== stage) {
      current = stage;
      position = due = 0n;
      ranges = [];
      next = 0;
    }
    const state = machine.frame;
    const ready = !advanced && !state[STOP] && budget > 0n;
    const previous = pending;
    pending = undefined;
    // Record the first actual re-entry, including the service response,
    // only if the same thread resumes on the same frame and in the same ISA.
    const resumed = previous && previous.stage === stage && ready && previous.frame === frame && previous.compat === compat;
    if (previous && !resumed) submit(previous.stage,previous.sample);
    let sample, prefix = 0n;
    if (resumed) {
      sample = previous.sample;
    } else if (stage && ready && budget >= 256n && position >= due && performance.now() >= next &&
        Atomics.load(control,stage * 3 - 2) < 128 &&
        (Atomics.load(control,stage * 3 - 1) < 16 || Atomics.load(control,stage * 3) < 4)) {
      if (!ranges.length) {
        ranges = images().filter(row => row.name.toLowerCase() === image);
        if (!ranges.length) next = performance.now() + 100;
      }
      // A short DLL call can fit entirely inside a scheduler slice.
      // Look again after a bounded prefix, without returning to the
      // guest scheduler or crossing a fault or a service boundary.
      let pc = state[PC], range = selected(pc);
      while (!range && ranges.length && stride && budget >= stride + 256n) {
        const n = resume.call(machine,stride);
        prefix += charge(n);
        if (n !== stride || state[STOP]) return prefix;
        budget -= n;
        if (Atomics.load(control,0) !== stage) break;
        pc = state[PC];
        range = selected(pc);
      }
      if (range && Atomics.add(control,stage * 3 - 2,1) < 128) {
        sample = {version:1, abi:ABI, image, rva:Number(pc - range.base),
          stage:stages[stage], thread:String(tid), retiredBefore:String(position), wide:!compat, parts:[]};
      }
    }
    if (!sample) return prefix + charge(resume.call(machine,budget,advanced,epoch));
    const {retired, stop, slice} = recordSlice(compiler, {
      space, frame, maximum, execution, longMode:!compat, session,
      lock:state[LOCK], lockMask:state[LOCK_MASK], versionedLocks:true,
    }, budget);
    if (slice) sample.parts.push(slice);
    if (slice && !resumed && Atomics.load(control,stage * 3) < 4 &&
        [11,12,13,14,15,16,20,28].includes(stop)) {
      pending = {sample, frame, compat, stage};
    } else if (sample.parts.length) {
      submit(stage,sample);
    }
    // Spread A01 samples across the guest work in each phase. Host
    // speed, trace overhead and time spent asleep should not use up the
    // sample cap early. A resumed service always bypasses this gate.
    if (slice && slice.retired >= 256 && stage >= 2) {
      due = position + BigInt(spacing[stage-2]);
      next = 0;
    } else {
      next = performance.now() + (slice && slice.retired >= 256 ? 450 : 170);
    }
    if (stop || retired === budget) return prefix + charge(retired);
    return prefix + charge(retired + resume.call(machine,budget-retired));
  };
}

// Only the top-level test page receives snapshots. CDP pulls them from
// memory. The loopback server keeps its read-only list of allowed assets.
function receive(name, game) {
  if (window.top !== window || location.protocol !== "http:") return;
  const saved = [];
  let control;
  window.Worker=class extends Worker {
    constructor(...args) {
      super(...args);
      if (!new URL(args[0],document.baseURI).pathname.endsWith("/server-worker.js")) return;
      this.addEventListener("message",event=>{
        const data=event.data;
        if (data?.kind!==name) return;
        event.stopImmediatePropagation();
        if (data.control) control=data.control;
        if (data.sample) saved.push(data.sample);
      },true);
    }
  };
  window[name] = op => {
    if (op === "take") return saved.shift() ?? null;
    if (op === "done") {
      if (!control) throw Error("No recording worker");
      Atomics.store(control,0,0);
      if (!saved.length) throw Error("No CPU recording, attempts by stage " +
        [1,4,7].map(i=>Atomics.load(control,i)).join(", "));
      return saved.length;
    }
    if (game === "tm") {
      if (op === "white") Atomics.store(control,0,2);
      if (op === "ready" || op === "driven") Atomics.store(control,0,0);
      if (op === "drive") Atomics.store(control,0,3);
    }
  };
}

// Keep the capture tied to an image offset across ASLR. Only the
// initial entry is filtered. Service responses keep their actual PC.
export function recordingPages(values=[]) {
  if (!Array.isArray(values) || values.length>64) throw RangeError("Expected up to 64 recording pages");
  return [...new Set(values.map(s=>{
    if (typeof s!=="string" || !/^(?:0x[0-9a-f]+|[0-9]+)$/i.test(s) || Number(s)>0xffffffff)
      throw RangeError("Expected a 32-bit image RVA for --record-page");
    return Number(s)>>>12;
  }))];
}

export function instrumentRecording(runtime, assets, game, {
  loading = 500_000_000, driving = 100_000_000, entries, imageName, stride,
} = {}) {
  const pages = recordingPages(entries);
  if (stride !== undefined && (!Number.isSafeInteger(stride) || stride < 256))
    throw RangeError("Expected at least 256 instructions for --record-stride");
  const spacing = [loading,driving];
  if (spacing.some(n => !Number.isSafeInteger(n) || n <= 0))
    throw new RangeError("Expected a positive instruction interval");
  const name = randomUUID();
  // Match a loaded image, never a host path. Keep its RVA filter
  // independent of the address chosen by the guest loader.
  if (imageName !== undefined && (typeof imageName!=="string" ||
      !/^[a-z0-9_][a-z0-9_.-]{0,120}\.(?:exe|dll)$/i.test(imageName)))
    throw RangeError("Expected an EXE or DLL name for --record-image");
  const image = imageName?.toLowerCase() ?? (game === "tm" ? "tmforever.exe" : "unityplayer.dll");
  let target = "run.js";
  let source = (assets.get(target) ?? readFileSync(join(runtime,"assets",target))).toString();
  function edit(marker, text) {
    if (source.split(marker).length !== 2) throw Error("Rebuild the Pulmu runtime before recording at " + marker);
    source = source.replace(marker, () => text);
  }
  const anchor = "const instances = new Map();";
  edit(anchor,anchor+"\n"+recordSlice+"\nconst record=("+recordProcess+")("+
    JSON.stringify(name)+","+JSON.stringify(image)+",compiler,execution,space,maximum,traceImages,options.tid,options.recordControl,"+
    JSON.stringify(spacing)+","+JSON.stringify(pages)+","+(stride ?? 0)+"n);");
  // Let all initial slice entries reach the sampler, even on warm pages.
  edit("if (!trace && machine.warmChain) {","if (false) {");
  const quantum = "retired = compat ? machine.runQuantum(budget, advanced, epoch) : machine.run(budget, advanced, epoch);";
  edit(source.includes(quantum) ? quantum : "retired = machine.run(budget, advanced, epoch);",
    "retired = record(machine, frame, budget, compat, advanced, epoch);");
  assets.set(target,Buffer.from(source));
  target = "server-worker.js";
  source = (assets.get(target) ?? readFileSync(join(runtime,"assets",target))).toString();
  const marker = "const keyGeneration = new Int32Array(new SharedArrayBuffer(4));";
  edit(marker,marker+"\n  const recordControl = new Int32Array(new SharedArrayBuffer(40));\n"+
    "  recordControl[0] = "+Number(game !== "tm")+";\n"+
    "  postMessage({kind:"+JSON.stringify(name)+",control:recordControl});");
  edit("keyGeneration:keyGeneration.buffer,", "keyGeneration:keyGeneration.buffer, recordControl,");
  const msg = "function receive({data:msg,currentTarget}) {";
  edit(msg,msg+"\n        if (msg.kind==="+JSON.stringify(name)+") return postMessage(msg);");
  assets.set(target,Buffer.from(source));
  const hook = "window["+JSON.stringify(name)+"]";
  async function control(call,op) {
    const {result,exceptionDetails} = await call("Runtime.evaluate",{
      expression:hook+"("+JSON.stringify(op)+")", returnByValue:true,
    });
    if (exceptionDetails) throw Error(exceptionDetails.exception?.description || exceptionDetails.text);
    return result.value;
  }
  return {
    install:call => call("Page.addScriptToEvaluateOnNewDocument",{
      source:"("+receive+")("+JSON.stringify(name)+","+JSON.stringify(game)+")",
    }),
    stage:control,
    async save(call,out) {
      const count = await control(call,"done");
      if (!Number.isInteger(count) || count < 1 || count > 40) throw Error("Invalid CPU sample count: "+count);
      const root = join(out,"segments");
      mkdirSync(root,{recursive:true});
      const totals = {};
      for (let i = 1; i <= count; ++i) {
        const sample = await control(call,"take");
        if (sample?.image !== image || !["unity","loading","driving"].includes(sample.stage))
          throw Error("Invalid CPU sample");
        const path = join(root,String(i).padStart(3,"0")+".json");
        writeFileSync(path,JSON.stringify(sample)+"\n",{flag:"wx",mode:0o600});
        totals[sample.stage] = (totals[sample.stage] ?? 0) + 1;
      }
      console.log("Saved local CPU recordings",totals,root);
    },
  };
}
