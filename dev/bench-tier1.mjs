// SPDX-License-Identifier: MIT
// Compare the shipping process adapters with identical
// Windows programs. No Pulmu broker, higher-tier compiler or DLL pack.
// The in-process broker compiles synchronously and installs on the next
// worker slice. Use dev:helltaker --tier1 for real asynchronous workers.
import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {createHash} from "node:crypto";
import {readFileSync,writeFileSync} from "node:fs";
import {cpus} from "node:os";
import {join} from "node:path";
import {parseArgs} from "node:util";
import {buildControls,cold,controls,fanout,handlers,scene} from "./tier1-cases.mjs";
import {windowsTestRuntime} from "./windows-test-runtime.mjs";

const fixtures=["pulmu","hot","cycle","dispatch","vary","pages","guards","inline","retarget",
  "leaf","heap","accessors","alloc","branch","crt","link","math","pack","thunk"];
const defaults=["pulmu","hot","cycle","dispatch","vary","pages","leaf","heap"];
const noop=()=>{};
const now=()=>performance.now();
const digest=bytes=>createHash("sha256").update(bytes).digest("hex");

function runtime(root,standalone) {
  const read=name=>readFileSync(join(root,"assets",name));
  const image=read("process.wasm");
  const module=new WebAssembly.Module(image);
  const sections=WebAssembly.Module.customSections(module,"execute.pulmu");
  assert.equal(sections.length,Number(standalone),"Unexpected CPU in "+root);
  const cpuCompiler=standalone ? new WebAssembly.Module(sections[0]) : undefined;
  const source=["process-services.js","pe.js","api-set-schema.js","run.js"]
    .map(name=>read(name).toString("utf8")).join("\n");
  const [run,create]=new Function(source+"\nreturn [runExecutable,RPC_THREAD_CREATE]")();
  return {root,module,cpuCompiler,run,create,sha256:digest(image)};
}

async function launch({module,cpuCompiler,run,create},file,libraries,probe) {
  const pending=new Map(),slices=[];
  let core,stats,modules=0,bytes=0,calls=0,handbacks=0;
  const execution={attach(c){core=c;},beginMapping:noop,endMapping:noop,
    release:noop,acquire:noop,checkpoint:noop};
  const timing={bindCycles:noop,resume:noop,pause:noop,elapsed:now};
  // Register a suspended peer in each real process so the measured
  // thread uses shared memory. No second worker or scheduling noise.
  let registered=false;
  const peerHandle=0x480, peerId=237;
  const peer=options.peer ? {
    registerThread({tid}) {
      assert.equal(tid,peerId);
      assert(!registered);
      registered=true;
    },
    request({op,handle}) {
      assert.equal(op,create);
      assert.equal(handle,1,"Expected a suspended thread");
      return {status:0,values:[peerHandle,peerId]};
    },
  } : undefined;
  // One producer and one subscriber. Publication already queues its
  // module, so a following request for that generation needs no reply.
  const jit={
    publish({slot,generation,bytes:code}) {
      assert(!cpuCompiler);
      bytes+=code.length;
      pending.set(slot,{generation,module:new WebAssembly.Module(code)});
    },
    request:noop,retire({slot}) { pending.set(slot,null); },
    hasNotifications:()=>false,
    traceCpu:probe && cpuCompiler ? event=>{if (event.final) stats=event;} : undefined,
    install(c) {
      if (peer && !slices.length) {
        // Keep normal standalone DLL resolution and teardown intact.
        Object.assign(processOptions,peer);
        try { assert.equal(c.CreateThread(0n,0n,c.pc(),0n,4,0n),BigInt(peerHandle)); }
        finally { delete processOptions.request; delete processOptions.registerThread; }
        assert(registered);
      }
      slices.push({ms:now(),charged:Number(c.threadInstructionCharge())});
      if (!pending.size) return;
      const table=c.jitTable;
      const versions=new BigUint64Array(c.memory.buffer,Number(c.jitVersions()),table.length);
      for (const [slot,entry] of pending) {
        let target=null;
        if (entry) {
          const env={memory:c.memory,table:c.__indirect_function_table};
          const f=new WebAssembly.Instance(entry.module,{env}).exports.f;
          // Only the extra diagnostic run crosses JS for each kwemu entry.
          function observe(...args) {
            const result=f(...args);
            ++calls;
            if ((result&255n)<64n) ++handbacks;
            return result;
          }
          target=probe ? new WebAssembly.Instance(probe,{env:{observe}}).exports.f : f;
          ++modules;
        }
        table.set(slot,target);
        versions[slot]=entry?.generation??0n;
      }
      pending.clear();
    },
  };
  const processOptions={cpuCompiler,libraries,jit,execution,timing};
  const begin=now();
  const exit=await run(module,file,noop,processOptions);
  const end=now();
  assert.equal(exit,42);
  assert.equal(core.pulmuRetired?.()??0n,0n,"Unexpected legacy optimization");
  const charged=Number(core.threadInstructionCharge());
  assert(charged>0 && slices.length);
  if (probe) {
    if (!cpuCompiler) return {charged,modules,bytes,calls,handbacks};
    assert(stats);
    assert.equal(stats.tier2Retired,0n);
    assert(stats.entries.every(e=>e.tier==="tier1" || e.cache==="host"));
    // The adapter also uses the AOT counter for verified service thunks.
    const host=stats.entries.reduce((n,e)=>e.cache==="host" ? n+e.retired : n,0n);
    assert.equal(stats.precompiledRetired,host,"Unexpected DLL pack");
    return {charged,modules:stats.installed,calls:Number(stats.calls),retired:Number(stats.retired),
      hostCalls:Number(stats.builtinCalls),outsideJit:charged-Number(stats.retired)};
  }
  // Sample at normal slice boundaries. Exclude startup and shutdown from
  // the middle rate and omit the estimate for short or sparse programs.
  const first=slices[0].ms;
  const middle=slices.filter(s=>s.charged>=charged*.15 && s.charged<=charged*.85);
  const a=middle[0],b=middle.at(-1);
  const ns=middle.length>=3 && b.charged-a.charged>=charged*.4
    ? (b.ms-a.ms)*1e6/(b.charged-a.charged) : null;
  return {charged,setupMs:first-begin,executionMs:end-first,totalMs:end-begin,middleNs:ns};
}

function median(values) {
  if (values.includes(null)) return null;
  const a=[...values].sort((x,y)=>x-y);
  return (a[(a.length-1)>>1]+a[a.length>>1])/2;
}

function summarize(samples) {
  const ms=median(samples.map(s=>s.executionMs));
  return {ms,madMs:median(samples.map(s=>Math.abs(s.executionMs-ms))),
    middleNs:median(samples.map(s=>s.middleNs)),samples};
}

async function compare(name,file,engines,libraries,rounds,probe,reverse) {
  const samples=[[],[]];
  let charged;
  // The first launch warms the host compiler. Each launch, including
  // measured ones, gets a fresh process instance and an empty JIT cache.
  for (let i=0;i<=rounds;++i) {
    const first=(i+reverse)%2;
    for (const j of [first,1-first]) {
      const row=await launch(engines[j],file,libraries);
      charged??=row.charged;
      assert.equal(row.charged,charged,name+" instruction charge");
      if (i) samples[j].push(row);
    }
  }
  const [kwemu,pulmu]=samples.map(summarize);
  if (probe) {
    for (const [i,summary] of [kwemu,pulmu].entries()) {
      summary.trace=await launch(engines[i],file,libraries,probe);
      assert.equal(summary.trace.charged,charged);
      if (!cold.includes(name)) assert(summary.trace.calls>0,name+" did not enter the JIT");
    }
  }
  return {name,sha256:digest(file),charged,kwemu,pulmu,ratio:pulmu.ms/kwemu.ms};
}

const {values:options,positionals}=parseArgs({allowPositionals:true,options:{
  kwemu:{type:"string"},pulmu:{type:"string"},rounds:{type:"string"},out:{type:"string"},peer:{type:"boolean"},
  all:{type:"boolean"},controls:{type:"boolean"},cold:{type:"boolean"},fanout:{type:"boolean"},scene:{type:"boolean"},
  handlers:{type:"boolean"},detail:{type:"boolean"},help:{type:"boolean"},
}});
if (options.help) {
  console.log("node dev/bench-tier1.mjs [--kwemu DIR] [--pulmu DIR] [--rounds N] [--detail] [--peer] [--out JSON] [--all | --controls | --cold | --fanout | --scene | --handlers | CASE...]\n"+
    "Both directories must be built with --with-tests. Omit to use the Windows development runtimes.\n"+
    "--detail uses wat2wasm for a separate call-count run. --all runs "+fixtures.join(", ")+".\n"+
    "--peer registers a suspended guest thread in both processes before timing. Only the main thread runs.\n"+
    "--controls uses Zig to vary one factor at a time. Cases include "+controls.join(", ")+".\n"+
    "--cold uses Zig to test distinct loops with varying trip counts. Cases include "+cold.join(", ")+".\n"+
    "--fanout varies the number of indirect call targets at a fixed call count. Cases include "+fanout.join(", ")+".\n"+
    "--handlers dispatches to varied Win64 functions with conditional writes. Cases include "+handlers.join(", ")+".\n"+
    "--scene updates a Win64 scene graph in three traversal modes. Cases include "+scene.join(", ")+".");
} else {
  const rounds=Number(options.rounds??6);
  if (!Number.isSafeInteger(rounds)||rounds<1) throw Error("Expected a positive integer for --rounds");
  if ([options.all,options.controls,options.cold,options.fanout,options.scene,options.handlers,positionals.length].filter(Boolean).length>1)
    throw Error("Choose --all, --controls, --cold, --fanout, --scene, --handlers or named cases");
  const cases=options.all ? fixtures : options.controls ? controls : options.cold ? cold :
    options.fanout ? fanout : options.scene ? scene : options.handlers ? handlers : positionals.length ? positionals : defaults;
  for (const name of cases)
    if (![fixtures,controls,cold,fanout,scene,handlers].some(group=>group.includes(name))) throw Error("Unknown fixture "+name);
  const built=buildControls(cases);
  const probe=options.detail ? new WebAssembly.Module(execFileSync("wat2wasm",
    [join(import.meta.dirname,"x64-jit/trace.wat"),"-o","-"],{windowsHide:true})) : undefined;
  const engines=[runtime(options.kwemu??windowsTestRuntime(),false),
    runtime(options.pulmu??windowsTestRuntime({"pulmu-cpu":true}),true)];
  const libraries=Object.fromEntries(["kernelbase","ucrtbase","shlwapi","gdi32","user32","ole32",
    "combase","rpcrt4","version","oleaut32","shell32"].map(name=>
      [name+".dll",readFileSync(join(engines[0].root,"assets",name+".dll"))]));
  const report={node:process.version,v8:process.versions.v8,cpu:cpus()[0].model,rounds,peer:!!options.peer,
    engines:engines.map(({root,sha256})=>({root,sha256})),results:[]};
  console.log("Median execution ms (kwemu, Pulmu) | Pulmu / kwemu | middle ns per instruction (kwemu, Pulmu)");
  for (const [i,name] of cases.entries()) {
    const path="tests/"+(name==="pulmu"?name:"pulmu-"+name)+".exe";
    const file=built.get(name)??readFileSync(join(engines[0].root,path));
    const row=await compare(name,file,engines,libraries,rounds,probe,i%2);
    const {kwemu:k,pulmu:p}=row;
    console.log(name.padEnd(12),k.ms.toFixed(2),p.ms.toFixed(2),row.ratio.toFixed(2)+"x",
      k.middleNs?.toFixed(2)??"-",p.middleNs?.toFixed(2)??"-");
    if (probe) console.log("  JIT entries",k.trace.calls,p.trace.calls,"modules",k.trace.modules,p.trace.modules);
    report.results.push(row);
  }
  if (options.out) writeFileSync(options.out,JSON.stringify(report,null,2)+"\n");
}
