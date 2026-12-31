// SPDX-License-Identifier: MIT
// Diagnostic only. Give one uninstrumented call and its verified control
// the same public entry. Measure the change from each module's own f.
// The speed target still uses the bare calculation in audit-runs.mjs.
import assert from "node:assert/strict";
import {readFileSync,writeFileSync} from "node:fs";
import {createHash} from "node:crypto";
import {benchCalls} from "../../pulmu/bench/direct-calls.mjs";
import {compareCycles,directMemory} from "../../pulmu/bench/cycle.mjs";
import {calculation} from "../../pulmu/bench/calculation.mjs";
import {PC} from "../../pulmu/runtime/js/flat.mjs";
import {summary} from "../../pulmu/bench/gap.mjs";
import {a01Calls} from "./a01-cases.mjs";

const sha=b=>createHash("sha256").update(b).digest("hex");
const source=readFileSync("build/wasm-compare/compiler.wasm");
const module=new WebAssembly.Module(source);
const series=JSON.parse(readFileSync(process.argv[2]??"build/a01-runs.json"));
const {timing}=series[0];
const result={compiler:sha(source),v8:process.versions.v8,timing,entries:[]};
const table=[];

function routes({part,head,mode,callGroup:{origin}},name,image) {
  const page=head&-4096n;
  const program=new WebAssembly.Module(image);
  const plain=directMemory(module,part,false,mode);
  const call=new WebAssembly.Instance(program,{env:plain.env}).exports.f;
  const data=directMemory(module,part,false,mode,undefined,{dispatch:true});
  const {engine,env,epoch,frame}=data;
  const f=new WebAssembly.Instance(program,{env}).exports.f;
  engine.linkPage(page,epoch,f,false,false);
  engine.markRegion(page,head,f,origin,0,false);
  // Only complete windows enter here. These controls are valid for
  // recorded inputs and budgets, never for an arbitrary guest call.
  return [
    {...plain,name,run:budget=>call(0n,origin,plain.epoch,0n,budget)},
    {...data,name:name+"Chain",run:budget=>engine.runChain(0n,budget,epoch,frame[PC])},
    {...data,name:name+"Slice",run:budget=>engine.runSlice(0n,budget)===1?budget:-1n},
  ];
}

for(const mode of ["exclusive","shared"])for(const {name,recording,sites} of a01Calls) {
  const sample=readFileSync("build/tiers/"+recording+".json");
  const images={};
  const {inspection:context}=benchCalls(module,JSON.parse(sample),{...sites,mode,abi:"adaptive",
    control:calculation(name),inspect:ctx=>ctx,
    save(k,b){
      if(k===name)images.direct=b;
      if(k==="groupAdaptive")images.jit=b;
    }});
  const {head,windows}=context;
  assert(windows.length && windows.every(w=>w.before[PC]===head && w.budget>0n && w.budget<=50000n));
  const ident={compiler:result.compiler,v8:result.v8,timing,input:sha(sample),
    direct:sha(images.direct),jit:sha(images.jit)};
  const reports=series.filter(r=>r.mode===mode && r.entries);
  assert.equal(reports.length,3);
  for(const {compiler,v8,timing,entries} of reports) {
    const call=entries.find(r=>r.name===name);
    assert.deepEqual({compiler,v8,timing,input:call.sha256,direct:call.control.hash,
      jit:call.results.find(r=>r.name==="groupAdaptive").hash},ident);
  }
  const names=["direct","jit"];
  const rows=names.flatMap(k=>routes(context,k,images[k]));
  const {timings,orders}=compareCycles(rows,windows,timing);
  const ns=k=>timings.find(t=>t.mode===k).ns;
  const median=xs=>summary(xs).median.toFixed(1);
  for(const body of names) {
    const base=ns(body);
    const delta=k=>median(ns(body+k).map((x,i)=>x-base[i]));
    table.push({mode,name,body,ns:median(base),chainExtraNs:delta("Chain"),sliceExtraNs:delta("Slice")});
  }
  result.entries.push({name,mode,input:ident.input,direct:ident.direct,jit:ident.jit,
    windows:windows.length,timings,orders});
}
console.table(table);
writeFileSync("build/a01-entry.json",JSON.stringify(result)+"\n");
