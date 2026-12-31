// SPDX-License-Identifier: MIT
// Compare two execution policies on identical Windows programs and
// one process image. Use a fresh instance and JIT pool for each launch.
import assert from "node:assert/strict";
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

function runtime(root) {
  const read=name=>readFileSync(join(root,"assets",name));
  const image=read("process.wasm");
  const source=["process-services.js","pe.js","api-set-schema.js","run.js"]
    .map(name=>read(name).toString("utf8")).join("\n");
  return {root,image,source,sha256:digest(image)};
}

function median(values) {
  if (values.includes(null)) return null;
  const a=[...values].sort((x,y)=>x-y);
  return (a[(a.length-1)>>1]+a[a.length>>1])/2;
}

function summarize(samples) {
  const ms=median(samples.map(s=>s.executionMs));
  return {ms,madMs:median(samples.map(s=>Math.abs(s.executionMs-ms))),
    middleNs:median(samples.map(s=>s.middleNs)),
    p95SliceMs:median(samples.map(s=>s.p95SliceMs)),maxSliceMs:median(samples.map(s=>s.maxSliceMs)),samples};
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
      charged??=row.charged;
      assert.equal(row.charged,charged,name+" instruction charge");
      if (i) samples[j].push(row);
    }
  }
  const [left,right]=samples.map(summarize);
  if (detail) {
    for (const [i,summary] of [left,right].entries()) {
      summary.trace=await sample(name,i,true);
      assert.equal(summary.trace.charged,charged);
      if (columns[i]==="tier0") {
        assert.equal(summary.trace.modules,0,name+" installed JIT code");
        assert.equal(summary.trace.calls,0,name+" entered JIT code");
        assert.equal(summary.trace.retired,0,name+" retired JIT instructions");
      } else if (summary.trace.baseline) {
        // A short program can exit with all its jobs still in flight.
        if (name==="hot") assert(summary.trace.calls>0,name+" did not enter the asynchronous JIT");
        assert.equal(summary.trace.baseline.failed,0,name+" failed compilation");
      } else if (!cold.includes(name) && !startup.includes(name)) {
        assert(summary.trace.calls>0,name+" did not enter the JIT");
      }
    }
  }
  return {name,sha256:digest(file),charged,[columns[0]]:left,[columns[1]]:right,ratio:right.ms/left.ms};
}

const {values:options,positionals}=parseArgs({allowPositionals:true,options:{
  runtime:{type:"string"},rounds:{type:"string"},out:{type:"string"},peer:{type:"boolean"},
  all:{type:"boolean"},controls:{type:"boolean"},cold:{type:"boolean"},startup:{type:"boolean"},fanout:{type:"boolean"},scene:{type:"boolean"},
  browser:{type:"boolean"},async:{type:"boolean"},handlers:{type:"boolean"},detail:{type:"boolean"},help:{type:"boolean"},
  tiers:{type:"boolean"},tier0:{type:"boolean"},promote:{type:"boolean"},
}});
const columns=options.tiers ? ["tier1","tier3"] : options.promote ? ["tier1","adaptive"] :
  options.async ? ["sync","worker"] : ["tier0","tier1"];
if (options.help) {
  console.log("node dev/bench-tier1.mjs [--runtime DIR] [--rounds N] [--detail] [--peer] [--browser] [--async | --tier0 | --tiers | --promote] [--out JSON] [--all | --controls | --cold | --startup | --fanout | --scene | --handlers | CASE...]\n"+
    "Build with --with-tests or omit --runtime to use the Windows development build.\n"+
    "--detail adds a separate call-count run. --all runs "+fixtures.join(", ")+".\n"+
    "--browser measures the same binaries in a dedicated headless Chrome worker.\n"+
    "--async compares synchronous and asynchronous Tier 1 in Chrome.\n"+
    "--tier0 compares the generated interpreter with synchronous Tier 1 (default).\n"+
    "--tiers compares synchronous Tier 1 and Tier 3 at a fixed 48 visits.\n"+
    "--promote compares async Pulmu Tier 1 with and without automatic Tier 3 promotion in Chrome.\n"+
    "--peer registers a suspended guest thread in both processes before timing. Only the main thread runs.\n"+
    "--controls uses Zig to vary one factor at a time. Cases include "+controls.join(", ")+".\n"+
    "--cold uses Zig to test distinct loops with varying trip counts. Cases include "+cold.join(", ")+".\n"+
    "--startup varies the number of passes over 4096 distinct blocks. Cases include "+startup.join(", ")+".\n"+
    "--fanout varies the number of indirect call targets at a fixed call count. Cases include "+fanout.join(", ")+".\n"+
    "--handlers dispatches to varied Win64 functions with conditional writes. Cases include "+handlers.join(", ")+".\n"+
    "--scene updates a Win64 scene graph in three traversal modes. Cases include "+scene.join(", ")+".");
} else {
  if ([options.async,options.tier0,options.tiers,options.promote].filter(Boolean).length>1)
    throw Error("Choose one of --async, --tier0, --tiers and --promote.");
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
  const build=runtime(options.runtime??windowsTestRuntime());
  const engines=options.tiers ? [1,3].map(tier=>({...build,tier})) :
    options.promote ? [false,true].map(promote=>({...build,background:true,promote})) :
    options.async ? [build,{...build,background:true}] : [{...build,tier:0},build];
  const libraries=Object.fromEntries(["kernelbase","ucrtbase","shlwapi","gdi32","user32","ole32",
    "combase","rpcrt4","version","oleaut32","shell32"].map(name=>
      [name+".dll",readFileSync(join(engines[0].root,"assets",name+".dll"))]));
  const report={cpu:cpus()[0].model,rounds,peer:!!options.peer,async:!!(options.async||options.promote),
    tier0:columns[0]==="tier0",tiers:!!options.tiers,promote:!!options.promote,
    engines:engines.map(({root,sha256,tier,background,promote},i)=>({root,sha256,tier:tier??1,
      label:columns[i],background:!!background,promote:!!promote})),results:[]};
  const files=new Map(cases.map(name=>{
    const path="tests/"+(name==="pulmu"?name:"pulmu-"+name)+".exe";
    return [name,built.get(name)??readFileSync(join(engines[0].root,path))];
  }));
  async function measure(sample,host) {
    Object.assign(report,host);
    const [a,b]=columns;
    console.log(`Median execution ms (${a}, ${b}) | ${b} / ${a} | middle ns per instruction (${a}, ${b})`);
    for (const [i,name] of cases.entries()) {
      const row=await compare(name,files.get(name),sample,rounds,options.detail,i%2);
      const k=row[columns[0]],p=row[columns[1]];
      console.log(name.padEnd(12),k.ms.toFixed(2),p.ms.toFixed(2),row.ratio.toFixed(2)+"x",
        k.middleNs?.toFixed(2)??"-",p.middleNs?.toFixed(2)??"-");
      if (options.detail) console.log("  JIT entries",k.trace.calls,p.trace.calls,"modules",k.trace.modules,p.trace.modules);
      if (options.detail && (options.promote || options.tiers))
        console.log("  Tier 3 retired",p.trace.tier3Retired,"of",row.charged,
          "baseline repairs retired",p.trace.repairRetired);
      report.results.push(row);
    }
  }
  if (options.browser || report.async) {
    await inBrowser({engines,files,libraries,peer:report.peer},measure);
  } else {
    const prepared=engines.map(prepare);
    await measure((name,i,detail)=>launch(prepared[i],files.get(name),libraries,detail,report.peer),
      {node:process.version,v8:process.versions.v8});
  }
  if (options.out) writeFileSync(options.out,JSON.stringify(report,null,2)+"\n");
}
