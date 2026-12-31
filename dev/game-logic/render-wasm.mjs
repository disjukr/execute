// SPDX-License-Identifier: MIT
import {readFileSync,writeFileSync} from "node:fs";
import {execFileSync} from "node:child_process";
import {gzipSync} from "node:zlib";
import {join} from "node:path";
import assert from "node:assert/strict";
import {createHash} from "node:crypto";

const root="build/wasm-compare";
const path=f=>join(root,f);
const read=f=>readFileSync(path(f),"utf8");
const data=JSON.parse(read("manifest.json"));
const {cases}=data;
if(process.argv.includes("--auto")){
  const audit=JSON.parse(readFileSync("build/a01-auto-exclusive.json"));
  assert.equal(audit.compiler,data.compiler);
  for(const {name,input,timed,control=name} of audit.rows){
    const group=cases[name];
    assert.equal(createHash("sha256").update(readFileSync("build/tiers/"+group.recording+".json")).digest("hex"),input);
    assert.equal(group.trips,timed.trips);
    assert.equal(group.modules[control].sha256,timed.gap.sha256);
    assert.equal(group.modules.tier2.sha256,timed.tier2.sha256);
    const {bytes,sha256,selection}=timed.candidate.tier2;
    const file=name+"-auto";
    const wasm=readFileSync("build/a01-auto-exclusive-"+name+".wasm");
    assert.equal(createHash("sha256").update(wasm).digest("hex"),sha256);
    writeFileSync(path(file+".wasm"),wasm);
    group.modules.auto={file,bytes,sha256};
    group.pass=selection?.applied;
  }
  const calls=JSON.parse(readFileSync("build/a01-calls-shared.json"));
  assert.equal(calls.compiler,data.compiler);
  for(const {name,sha256,control,results} of calls.entries){
    const group=cases[name];
    assert.equal(createHash("sha256").update(readFileSync("build/tiers/"+group.recording+".json")).digest("hex"),sha256);
    assert.equal(group.modules[name].sha256,control.hash);
    assert.equal(group.modules.groupAdaptive.sha256,results.find(r=>r.name==="groupAdaptive").hash);
  }
}
const files={},binaries={};
function stats(wat){
  const ops=wat.split(/\r?\n/).map(s=>s.trim().split(/[\s)]/)[0]).filter(s=>/^[a-z]/.test(s));
  const count=re=>ops.filter(s=>re.test(s)).length;
  return {ops:ops.length,memory:count(/\.(?:atomic\.)?(?:load|store)|^memory\./),
    branch:count(/^(?:if|br|br_if|br_table|loop)$/),calls:count(/^(?:return_)?call/),
    float:count(/^f(?:32|64)\.(?:mul|add|sub|div|abs|neg|lt|gt|le|ge)$/)};
}
for(const [name,group] of Object.entries(cases)){
  if(group.entries)group.asm=read(name+".asm");
  if(group.control)group.source=read(name+"-control.wat");
  for(const m of Object.values(group.modules)){
    const file=m.file;
    assert.equal(createHash("sha256").update(readFileSync(path(file+".wasm"))).digest("hex"),m.sha256);
    execFileSync("wasm2wat",[path(file+".wasm"),"--enable-all","--generate-names","-o",path(file+".wat")],{windowsHide:true});
    const wat=read(file+".wat");
    files[file]=wat;
    binaries[file]=readFileSync(path(file+".wasm")).toString("base64");
    m.stats=stats(wat);
  }
}
const sources={},functions={};
for(const key of ["opening","trackmania","helltaker"]){
  const text=read(key+".wat");
  const parts=text.split(/^  (?=\(func )/m).slice(1);
  const compiled=files[key+"-direct"].split(/^  (?=\(func )/m).slice(1);
  assert.equal(parts.length,compiled.length);
  sources[key]=text;
  parts.forEach((part,i)=>{
    const name=part.match(/\(export "([^"]+)"/)?.[1]??part.match(/^\(func \$(\w+)/)[1];
    const body=compiled[i].split(/^  \((?:export|memory)/m)[0];
    functions[key+"."+name]={source:part.split(/^  ;;/m)[0].trimEnd().slice(0,i===parts.length-1?-1:undefined),compiled:body,stats:stats(body)};
  });
}
writeFileSync(path("stats.json"),JSON.stringify({cases,functions},null,2));
const trace="build/tiers/htvotestr418/round-1/engine-b/";
const {milestones}=JSON.parse(readFileSync(trace+"pulmu.json"));
let t=0,n=0,cpu=0;
data.stages=milestones.map(({scene,ms,stats,threads})=>{
  const main=threads.find(x=>x.thread==="1/32/36").cpuMs;
  const row=[scene,ms,ms-t,Number(stats.retired)-n,main-cpu];
  t=ms;n=Number(stats.retired);cpu=main;
  return row;
});
const {entries}=JSON.parse(readFileSync(trace+"pulmu-start-costs.json"));
const total=entries.reduce((sum,x)=>sum+x.estimatedMs,0);
data.top=entries.slice(0,10).map(x=>[Number(x.pc).toString(16),x.image,x.samples,x.estimatedMs/total*100]);
writeFileSync(path("startup.json"),JSON.stringify({stages:data.stages,top:data.top,route:data.route},null,2));
const template=readFileSync(new URL("compare.html",import.meta.url),"utf8");
const payload=gzipSync(JSON.stringify({data,files,functions,sources,binaries})).toString("base64");
writeFileSync(path("index.html"),template.replace("/*PAYLOAD*/",JSON.stringify(payload)));
console.log(Object.keys(files).length,"modules",Object.keys(functions).length,"direct functions");
