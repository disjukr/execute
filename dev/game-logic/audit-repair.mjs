// SPDX-License-Identifier: MIT
// Run after dump-wasm.mjs. An optional older compiler supplies the
// baseline. Compile the observed repair with its original public roots,
// and time only the complete recorded calls at the first one.
import assert from "node:assert/strict";
import {readFileSync,writeFileSync} from "node:fs";
import {createHash} from "node:crypto";
import {importLimit} from "../../pulmu/bench/call-loop.mjs";
import {disassemble} from "../../pulmu/bench/costs.mjs";
import {assemble,checkedCuts,compareCycles,directMemory,snapshots} from "../../pulmu/bench/cycle.mjs";
import {summary} from "../../pulmu/bench/gap.mjs";
import {decodeRecording,describePart,fetchWindow} from "../../pulmu/bench/interval.mjs";
import {bind,sameState} from "../../pulmu/bench/replay.mjs";
import {Compiler,VERSIONED_LOCKS} from "../../pulmu/runtime/js/compiler.mjs";
import {PC} from "../../pulmu/runtime/js/flat.mjs";

const sha=b=>createHash("sha256").update(b).digest("hex");
const profile=readFileSync(process.argv[3]??"build/tiers/a01-votes-open/pulmu.json");
const {entries}=JSON.parse(profile);
const head=0x9b7590n,base=head&-4096n;
const owners=entries.filter(e=>e.tier==="tier1" && e.cache==="repair" &&
  BigInt(e.pc)===head && e.linkIndex===0);
assert.equal(owners.length,1);
const [owner]=owners;
const rows=entries.filter(r=>r.thread===owner.thread && r.bodyId===owner.bodyId)
  .sort((a,b)=>a.linkIndex-b.linkIndex);
assert.equal(rows.length,owner.links);
assert(rows.every((e,i)=>e.linkIndex===i && e.pageKey===owner.pageKey && e.cache==="repair"));
const roots=rows.map(e=>BigInt(e.pc));
assert(roots.every(pc=>(pc&-4096n)===base));
const timing={rounds:41,warmup:384,repeats:128};
const report={profile:sha(profile),v8:process.versions.v8,timing,body:owner.bodyId,
  observedBytes:owner.bodyBytes,roots:roots.map(pc=>pc.toString(16)),runs:[]};
const sources={};
if(process.argv[2])sources.before=readFileSync(process.argv[2]);
sources.current=readFileSync("build/wasm-compare/compiler.wasm");

function compile(bytes,part,mode) {
  const module=new WebAssembly.Module(bytes);
  const c=new Compiler(module);
  const code=fetchWindow(part,base);
  const data=directMemory(module,part,false,mode);
  const maximum=importLimit(code,false,data.maximum,owner.pageKey);
  c.load(code,base,false);
  const image=c.compile(roots,maximum,{tier:1,paged:true,relocate:true,shared:VERSIONED_LOCKS,
    follow:false,deopt:false,splitRepair:true});
  const artifact={module:new WebAssembly.Module(image),tier:1,starts:roots.map(pc=>Number(pc-base)),
    deopt:false,splitRepair:true};
  return {image,artifact,module,data};
}

// Count publications in a separate copy. No f32 store is reachable
// during preparation. Failed guards always resume the scalar repair.
function countCommits(image,data,windows) {
  const lines=disassemble(image);
  const head=lines.findIndex(s=>s.startsWith("(func $f "));
  const first=lines.findIndex((s,i)=>i>head && s.startsWith("f32.store"));
  assert(head>=0 && first>head);
  lines.splice(first,0,"(global.set $published (i32.add (global.get $published) (i32.const 1)))");
  lines.splice(head,0,'(global $published (export "published") (mut i32) (i32.const 0))');
  const probed=new WebAssembly.Module(assemble(lines.join("\n")));
  const {f,published}=new WebAssembly.Instance(probed,{env:data.env}).exports;
  function pass() {
    const from=published.value;
    for(const w of windows) {
      data.reset(w);
      const run=()=>f(0n,base,data.epoch,0n,w.budget);
      const retired=data.scope?data.scope(run):run();
      sameState({retired,frame:data.frame,pages:data.pages},w.expected,"publication");
    }
    return published.value-from;
  }
  return {cold:pass(),warm:pass()};
}

function linked(module,artifact,part,mode,trace) {
  const data=directMemory(module,part,false,mode,undefined,{dispatch:true,trace});
  const {env,engine,epoch,frame}=data;
  const exports=new WebAssembly.Instance(artifact.module,{env}).exports;
  const f=exports.j??exports.f;
  engine.linkPage(base,epoch,f,false,false);
  for(const pc of roots)engine.markJit(base,pc,f,0n,1,false,false,0);
  return {...data,run:budget=>engine.runChain(0n,budget,epoch,frame[PC])};
}

// Keep every complete interval. Do not select calls by branch outcome,
// page alignment, guard success or time.
for(const id of ["025","033"]) {
  const input=readFileSync("build/tiers/a01-diag15-a/segments/"+id+".json");
  const {parts,wide}=decodeRecording(JSON.parse(input));
  assert(!wide && parts.length===1);
  const [part]=parts,desc=describePart(part,false),ranges=[];
  const returns=new Set(desc.events.filter(e=>e[1]==="return").map(e=>e[0]));
  for(let i=0;i<part.pcs.length;i++) {
    if(part.pcs[i]!==head)continue;
    const entry=i;
    while(!returns.has(i)) {
      ++i;
      assert(i<part.pcs.length && (part.pcs[i]&-4096n)===base && !part.inputs.has(i));
    }
    ranges.push({entry,end:i+1,lengths:[i+1-entry]});
  }
  assert(ranges.length>0 && ranges.every(r=>r.lengths[0]===87));
  for(const mode of ["exclusive","shared"]) {
    const current=new WebAssembly.Module(sources.current);
    const ref=bind(current,part,false,-1,desc,false,mode);
    const windows=snapshots(ref,part,ranges,true);
    const work=windows.reduce((n,w)=>n+Number(w.budget),0);
    const programs=[],checks=[],images={};
    for(const [name,bytes] of Object.entries(sources)) {
      const {image,artifact,module,data}=compile(bytes,part,mode);
      const info=images[name]={compiler:sha(bytes),bytes:image.length,sha256:sha(image)};
      if(name==="current") {
        info.commits=countCommits(image,directMemory(module,part,false,mode),windows);
        assert.equal(info.commits.cold,windows.length);
        assert.equal(info.commits.warm,windows.length);
      }
      const probe=linked(module,artifact,part,mode,true);
      for(const w of windows) {
        probe.reset(w);
        const retired=probe.run(w.budget);
        sameState({retired,frame:probe.frame,pages:probe.pages},w.expected,name+" linked");
      }
      const metric=k=>roots.reduce((n,_,i)=>n+Number(probe.engine.jitMetric(i,k)),0);
      info.link={calls:metric(0),retired:metric(1),misses:metric(3),shortBudget:metric(4)};
      assert.deepEqual(info.link,{calls:windows.length,retired:work,misses:0,shortBudget:0});
      const variant={name,seed:windows[0],prepare:()=>({promotions:false,hotPaths:false,
        observe(_bytes,_wide,_limit,offer,_shared,at) {
          if(at===base)offer(artifact);
          return {publish(){},close(){}};
        }})};
      checks.push({name,cpu:bind(module,part,false,variant,desc,false,mode)});
      const {f}=new WebAssembly.Instance(artifact.module,{env:data.env}).exports;
      programs.push({...data,name,run:b=>f(0n,base,data.epoch,0n,b)},
        {...linked(module,artifact,part,mode,false),name:name+"Dispatch"});
    }
    const t=compareCycles(programs,windows,timing);
    const cuts=checkedCuts(ref,checks,windows);
    assert.equal(cuts,work);
    const ns=name=>t.timings.find(row=>row.mode===name).ns;
    const median=a=>summary(a).median.toFixed(3);
    console.log(id,mode,"calls",windows.length,"cuts",cuts,"publications",images.current.commits);
    for(const {name} of programs) {
      const times=ns(name);
      const line=[name,median(times),"ns/call"];
      if(images.before && name.startsWith("current")) {
        const old=ns(name.replace("current","before"));
        line.push("ratio",median(times.map((n,i)=>n/old[i])),"faster",times.filter((n,i)=>n<old[i]).length);
      }
      console.log(...line);
    }
    report.runs.push({id,mode,input:sha(input),images,cuts,...t});
  }
}
writeFileSync("build/a01-repair.json",JSON.stringify(report)+"\n");
