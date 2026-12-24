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
import {buildControls,cold,controls,fanout,handlers,scene,startup} from "./tier1-cases.mjs";
import {windowsTestRuntime} from "./windows-test-runtime.mjs";
import {prepare,launch} from "./tier1-runner.mjs";
import {inBrowser} from "./tier1-browser.mjs";

const fixtures=["pulmu","hot","cycle","dispatch","vary","pages","guards","inline","retarget",
  "leaf","heap","accessors","alloc","branch","crt","link","math","pack","thunk"];
const defaults=["pulmu","hot","cycle","dispatch","vary","pages","leaf","heap"];
const digest=bytes=>createHash("sha256").update(bytes).digest("hex");

// Exercise the normal pre-promotion interpreters. A zero threshold
// disables kwemu's shared paths and Pulmu's direct Win64 decoder.
// Change only these in-memory benchmark sources. Fail closed on a
// different adapter or a program long enough to reach the threshold.
function beforePromotion(source,standalone) {
  const target=standalone ? "warmup, follow:" : "core.setSharedJitThreshold?.(isI386(file) ? 32768 : 131072)";
  const replacement=standalone
    ? 'warmup: 0x7fffffff, onCompile(){throw Error("Unexpected Pulmu promotion");}, follow:'
    : "core.setSharedJitThreshold(0x7fffffff)";
  assert.equal(source.split(target).length,2,"Unknown Tier 1 adapter");
  return source.replace(target,replacement);
}

function runtime(root,standalone) {
  const read=name=>readFileSync(join(root,"assets",name));
  const image=read("process.wasm");
  const source=["process-services.js","pe.js","api-set-schema.js","run.js"]
    .map(name=>read(name).toString("utf8")).join("\n");
  return {root,standalone,image,source:options.interpreter?beforePromotion(source,standalone):source,sha256:digest(image)};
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

async function compare(name,file,sample,rounds,detail,reverse) {
  const samples=[[],[]];
  let charged;
  // The first launch warms the host compiler. Each launch, including
  // measured ones, gets a fresh process instance and an empty JIT cache.
  for (let i=0;i<=rounds;++i) {
    const first=(i+reverse)%2;
    for (const j of [first,1-first]) {
      const row=await sample(name,j,false);
      if (options.interpreter && j===0) assert.equal(row.publishedBytes,0,name+" published kwemu code");
      charged??=row.charged;
      assert.equal(row.charged,charged,name+" instruction charge");
      if (i) samples[j].push(row);
    }
  }
  const [kwemu,pulmu]=samples.map(summarize);
  if (detail) {
    for (const [i,summary] of [kwemu,pulmu].entries()) {
      summary.trace=await sample(name,i,true);
      assert.equal(summary.trace.charged,charged);
      if (options.interpreter) {
        assert.equal(summary.trace.modules,0,name+" installed JIT code");
        assert.equal(summary.trace.calls,0,name+" entered JIT code");
        if (i===1) assert.equal(summary.trace.retired,0,name+" retired JIT instructions");
      } else if (!cold.includes(name) && !startup.includes(name)) {
        assert(summary.trace.calls>0,name+" did not enter the JIT");
      }
    }
  }
  return {name,sha256:digest(file),charged,kwemu,pulmu,ratio:pulmu.ms/kwemu.ms};
}

const {values:options,positionals}=parseArgs({allowPositionals:true,options:{
  kwemu:{type:"string"},pulmu:{type:"string"},rounds:{type:"string"},out:{type:"string"},peer:{type:"boolean"},
  all:{type:"boolean"},controls:{type:"boolean"},cold:{type:"boolean"},startup:{type:"boolean"},fanout:{type:"boolean"},scene:{type:"boolean"},
  browser:{type:"boolean"},handlers:{type:"boolean"},interpreter:{type:"boolean"},detail:{type:"boolean"},help:{type:"boolean"},
}});
if (options.help) {
  console.log("node dev/bench-tier1.mjs [--kwemu DIR] [--pulmu DIR] [--rounds N] [--detail] [--peer] [--browser] [--interpreter] [--out JSON] [--all | --controls | --cold | --startup | --fanout | --scene | --handlers | CASE...]\n"+
    "Both directories must be built with --with-tests. Omit to use the Windows development runtimes.\n"+
    "--detail uses wat2wasm for a separate call-count run. --all runs "+fixtures.join(", ")+".\n"+
    "--browser measures the same binaries in a dedicated headless Chrome worker.\n"+
    "--interpreter keeps both engines on their normal pre-JIT paths.\n"+
    "--peer registers a suspended guest thread in both processes before timing. Only the main thread runs.\n"+
    "--controls uses Zig to vary one factor at a time. Cases include "+controls.join(", ")+".\n"+
    "--cold uses Zig to test distinct loops with varying trip counts. Cases include "+cold.join(", ")+".\n"+
    "--startup varies the number of passes over 4096 distinct blocks. Cases include "+startup.join(", ")+".\n"+
    "--fanout varies the number of indirect call targets at a fixed call count. Cases include "+fanout.join(", ")+".\n"+
    "--handlers dispatches to varied Win64 functions with conditional writes. Cases include "+handlers.join(", ")+".\n"+
    "--scene updates a Win64 scene graph in three traversal modes. Cases include "+scene.join(", ")+".");
} else {
  const rounds=Number(options.rounds??6);
  if (!Number.isSafeInteger(rounds)||rounds<1) throw Error("Expected a positive integer for --rounds");
  const groups={all:fixtures,controls,cold,startup,fanout,scene,handlers};
  const selected=Object.keys(groups).filter(key=>options[key]);
  if (selected.length>1 || (selected.length && positionals.length))
    throw Error("Choose one benchmark group or named cases");
  const cases=selected.length ? groups[selected[0]] : positionals.length ? positionals : defaults;
  for (const name of cases)
    if (!Object.values(groups).some(group=>group.includes(name))) throw Error("Unknown fixture "+name);
  const built=buildControls(cases);
  const probe=options.detail ? execFileSync("wat2wasm",
    [join(import.meta.dirname,"x64-jit/trace.wat"),"-o","-"],{windowsHide:true}) : undefined;
  const engines=[runtime(options.kwemu??windowsTestRuntime(),false),
    runtime(options.pulmu??windowsTestRuntime({"pulmu-cpu":true}),true)];
  const libraries=Object.fromEntries(["kernelbase","ucrtbase","shlwapi","gdi32","user32","ole32",
    "combase","rpcrt4","version","oleaut32","shell32"].map(name=>
      [name+".dll",readFileSync(join(engines[0].root,"assets",name+".dll"))]));
  const report={cpu:cpus()[0].model,rounds,peer:!!options.peer,interpreter:!!options.interpreter,
    engines:engines.map(({root,sha256})=>({root,sha256})),results:[]};
  const files=new Map(cases.map(name=>{
    const path="tests/"+(name==="pulmu"?name:"pulmu-"+name)+".exe";
    return [name,built.get(name)??readFileSync(join(engines[0].root,path))];
  }));
  async function measure(sample,host) {
    Object.assign(report,host);
    console.log("Median execution ms (kwemu, Pulmu) | Pulmu / kwemu | middle ns per instruction (kwemu, Pulmu)");
    for (const [i,name] of cases.entries()) {
      const row=await compare(name,files.get(name),sample,rounds,options.detail,i%2);
      const {kwemu:k,pulmu:p}=row;
      console.log(name.padEnd(12),k.ms.toFixed(2),p.ms.toFixed(2),row.ratio.toFixed(2)+"x",
        k.middleNs?.toFixed(2)??"-",p.middleNs?.toFixed(2)??"-");
      if (options.detail) console.log("  JIT entries",k.trace.calls,p.trace.calls,"modules",k.trace.modules,p.trace.modules);
      report.results.push(row);
    }
  }
  if (options.browser) {
    await inBrowser({engines,files,libraries,probe,peer:report.peer},measure);
  } else {
    const prepared=engines.map(prepare);
    const trace=probe && new WebAssembly.Module(probe);
    await measure((name,i,detail)=>launch(prepared[i],files.get(name),libraries,detail ? trace : undefined,report.peer),
      {node:process.version,v8:process.versions.v8});
  }
  if (options.out) writeFileSync(options.out,JSON.stringify(report,null,2)+"\n");
}
