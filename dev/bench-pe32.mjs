// SPDX-License-Identifier: MIT
// Run two Pulmu builds against complete private PE32 recordings.
import {parseArgs} from "node:util";
import {readFileSync,readdirSync,statSync,writeFileSync} from "node:fs";
import {basename,join} from "node:path";
import {createHash} from "node:crypto";
import {decodeRecording} from "../pulmu/bench/interval.mjs";
import {comparePe32,pe32Source} from "../pulmu/bench/pe32.mjs";
import {pe32Cases} from "../pulmu/bench/pe32-cases.mjs";
import {summary} from "../pulmu/bench/gap.mjs";

const {values,positionals}=parseArgs({allowPositionals:true,options:{
  before:{type:"string"},after:{type:"string"},out:{type:"string"},
  mode:{type:"string",default:"exclusive"},rounds:{type:"string",default:"15"},
  repeats:{type:"string",default:"8"},warmup:{type:"string",default:"32"},
  cuts:{type:"boolean"},slots:{type:"boolean"},synthetic:{type:"boolean"},help:{type:"boolean"},
}});
if(values.help) {
  console.log("node dev/bench-pe32.mjs --before DIR --after DIR [--mode exclusive|shared|checked]"+
    " [--rounds N --repeats N --warmup N] [--slots --cuts --out FILE] [--synthetic] [RECORDING_OR_DIRECTORY ...]\n"+
    "Use --synthetic for deterministic i386 code without external recordings.\n"+
    "--slots counts CPU frame accesses and executed Wasm operations in a separate untraced replay.\n"+
    "Supply process runtime directories or standalone Pulmu Wasm images. Keep recorded data private.");
  process.exit(0);
}
if(!values.before || !values.after || !(values.synthetic || positionals.length))
  throw Error("Expected two builds and recordings or --synthetic");
const sha=data=>createHash("sha256").update(data).digest("hex");
const config={mode:values.mode,rounds:Number(values.rounds),repeats:Number(values.repeats),
  warmup:Number(values.warmup),slots:!!values.slots,cuts:!!values.cuts};
const report={config,builds:[],runs:[]};
const sources=["before","after"].map(name=>{
  const path=values[name];
  let bytes;
  if(statSync(path).isDirectory()) {
    const image=new WebAssembly.Module(readFileSync(join(path,"assets","process.wasm")));
    const sections=WebAssembly.Module.customSections(image,"execute.pulmu");
    if(sections.length!==1) throw Error("Expected one Pulmu compiler in "+path);
    bytes=Buffer.from(sections[0]);
  } else bytes=readFileSync(path);
  report.builds.push({name,sha256:sha(bytes)});
  return pe32Source(name,new WebAssembly.Module(bytes));
});
function compare(file,input) {
  const {wide,parts}=decodeRecording(JSON.parse(input));
  if(wide) throw Error("Expected PE32 recording in "+file);
  for(const [index,part] of parts.entries()) {
    const run=comparePe32(sources,part,{...config,reverse:!!(report.runs.length%2)});
    report.runs.push({file:basename(file),input:sha(input),index,...run});
    console.log(basename(file),index,part.retired,run.results.map(r=>r.counters.jit).join("/"),
      run.ratio.median.toFixed(3),"±",run.ratio.mad.toFixed(3));
  }
}
if(values.synthetic) {
  for(const sample of pe32Cases(sources[0].module)) compare(sample.stage+".json",JSON.stringify(sample));
}
for(const path of positionals) {
  const files=statSync(path).isDirectory()?
    readdirSync(path).filter(n=>n.endsWith(".json")).sort().map(n=>join(path,n)):[path];
  for(const file of files) compare(file,readFileSync(file));
}
if(!report.runs.length) throw Error("No PE32 recordings");
const sum=(items,f)=>items.reduce((s,item)=>s+f(item),0);
const totals=sources.map(({name},i)=>{
  const rows=report.runs.map(r=>r.results[i]);
  const pages=rows.flatMap(r=>r.pages);
  const ms=Array.from({length:config.rounds},(_,n)=>sum(rows,r=>r.ms[n]));
  return {name,ms,median:summary(ms).median,compileMs:sum(pages,p=>p.compileMs??0),
    bytes:sum(pages,p=>p.wasmBytes??0),jit:sum(rows,r=>r.counters.jit),
    calls:sum(rows,r=>r.counters.calls),repairs:sum(rows,r=>r.counters.repairs),
    ...(config.slots && {loads:sum(rows,r=>r.probe?.loads??0),stores:sum(rows,r=>r.probe?.stores??0)})};
});
report.aggregate={parts:report.runs.length,retired:sum(report.runs,r=>r.retired),
  stops:sum(report.runs,r=>r.stops),totals,
  ratio:summary(totals[1].ms.map((x,i)=>x/totals[0].ms[i])),
  perPart:summary(report.runs.map(r=>r.ratio.median))};
console.log(JSON.stringify(report.aggregate,(k,v)=>k==="ms"?undefined:v));
if(values.out) writeFileSync(values.out,JSON.stringify(report)+"\n");
