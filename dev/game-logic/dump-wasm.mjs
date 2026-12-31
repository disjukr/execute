// SPDX-License-Identifier: MIT
import {execFileSync} from "node:child_process";
import {readFileSync,writeFileSync,mkdirSync} from "node:fs";
import {createHash} from "node:crypto";
import {join} from "node:path";
import assert from "node:assert/strict";
import {buildPulmuCompiler} from "../../pulmu/runtime/js/build.mjs";
import {Compiler,VERSIONED_LOCKS} from "../../pulmu/runtime/js/compiler.mjs";
import {decodeRecording,describePart} from "../../pulmu/bench/interval.mjs";
import {bind} from "../../pulmu/bench/replay.mjs";
import {snapshots,benchCycles,assemble} from "../../pulmu/bench/cycle.mjs";
import {benchCalls} from "../../pulmu/bench/direct-calls.mjs";
import {calculation} from "../../pulmu/bench/calculation.mjs";
import {recordedLoop} from "../../pulmu/bench/call-loop.mjs";
import {a01Loops,a01Calls} from "./a01-cases.mjs";

const dir="build/wasm-compare";
mkdirSync(dir,{recursive:true});
const path=name=>join(dir,name);
const digest=b=>createHash("sha256").update(b).digest("hex");
const read=name=>JSON.parse(readFileSync(name));
const compiler=process.argv.includes("--cached")?readFileSync(path("compiler.wasm")):buildPulmuCompiler();
writeFileSync(path("compiler.wasm"),compiler);
const mod=new WebAssembly.Module(compiler);
const manifest={compiler:digest(compiler),cases:{}};
function save(group,key,bytes){
  assert(bytes && WebAssembly.validate(bytes),group+" "+key);
  const file=group+"-"+key;
  writeFileSync(path(file+".wasm"),bytes);
  manifest.cases[group].modules[key]={file,bytes:bytes.length,sha256:digest(bytes)};
}
for(const game of ["opening","helltaker","trackmania"]){
  const source=readFileSync(new URL(game+".wat",import.meta.url),"utf8");
  manifest.cases[game]={modules:{}};
  writeFileSync(path(game+".wat"),source);
  save(game,"direct",assemble(source));
}
execFileSync("python",["dev/game-logic/mono-methods.py","build/graphics/helltaker",path("methods.json"),
  "build/tm/runtime/tests/content/tm/TmForever.exe"],{stdio:"inherit",windowsHide:true});
for(const {name,token,base,entries,listing,code} of read(path("methods.json"))){
  const bytes=Buffer.from(code,"hex");
  const info=manifest.cases[name]={token,base,entries,modules:{},instructions:listing.length};
  writeFileSync(path(name+".asm"),listing.join("\n")+"\n");
  for(const tier of [1,3]){
    for(let i=0;i<entries.length;i+=64){
      const cpu=new Compiler(mod);
      const origin=BigInt(entries[i]);
      cpu.load(bytes.subarray(Number(origin-BigInt(base))),origin,!!token);
      const wasm=cpu.compile(entries.slice(i,i+64).map(BigInt),262144n,{tier,shared:VERSIONED_LOCKS,paged:true,relocate:true,deopt:true});
      save(name,"tier"+tier+(entries.length>64?"-"+(i/64+1):""),wasm);
    }
  }
  console.log(name,entries.length,Object.keys(info.modules));
}
const trace=name=>read("build/tiers/"+name+".json");
const groups=recordedLoop(trace("a01-wide63tr/pulmu"),0x9cc130n,0x9cec2bn);
const options={rounds:0,warmup:0,repeats:1};
const timed={rounds:31,warmup:192,repeats:96};
const model=new WebAssembly.Instance(new WebAssembly.Module(readFileSync(path("opening-direct.wasm")))).exports;
const buf=Buffer.from(model.memory.buffer);
const scene=readFileSync("build/graphics/helltaker/Helltaker_Data/level0");
assert.equal(digest(scene),"e9155aed2b2e9525542cbd7149adfe8b286cb8a58d89cea8509da8be14d0bf98");
buf.set(scene);
assert.deepEqual(model.opening(0,0),[-1,8]);
manifest.route=Array.from(new Int32Array(buf.buffer,65536,8));
assert.deepEqual(manifest.route,[0,1,2,3,4,5,6,7]);
assert.deepEqual(model.opening(0,1),[-2,2]);
assert.deepEqual(model.opening(0,2),[-3,3]);
function views(part,w){
  return (a,n,after=false)=>{
    const j=part.map.get(a&-4096n).index,i=Number(a&4095n);
    assert(i+n<=4096);
    return (after?w.expected.pages[j]:w.pages[j].initial).subarray(i,i+n);
  };
}
{
  const recording="ht13cap5/segments/004";
  const {parts:[part],wide}=decodeRecording(trace(recording));
  const cpu=bind(mod,part,wide,-1,describePart(part,wide),false,"shared");
  const ranges=[];
  for(let i=0;i<part.pcs.length;i++)if(part.pcs[i]===0x12a5f70n){
    let end=i;
    while(part.pcs[end]>=0x12a5000n && part.pcs[end]<0x12a7000n)end++;
    ranges.push({entry:i,end,lengths:[end-i]});
  }
  const windows=snapshots(cpu,part,ranges,true);
  const info=manifest.cases.copy={recording,modules:{},sizes:[],trips:windows.length};
  assert.equal(windows.length,5);
  for(const w of windows){
    const at=views(part,w),dst=w.before[1],src=w.before[2],n=Number(w.before[8]);
    assert(n>0 && n<=32 && (dst+BigInt(n)<=src || src+BigInt(n)<=dst));
    assert.equal(w.expected.frame[0],dst);
    info.sizes.push(n);
    buf.set(at(src,n),0);
    buf.set(at(dst,n),64);
    model.copy(64,0,n);
    assert.deepEqual(buf.subarray(64,64+n),at(dst,n,true));
  }
  for(const [base,end,entries] of [[0x12a5f70n,0x12a6000n,[0x12a5f70n,0x12a5fc0n,0x12a5fe0n]],
    [0x12a605fn,0x12a60c8n,[0x12a605fn,0x12a60b0n]]]){
    for(const tier of [1,3]){
      const c=new Compiler(mod);
      c.load(views(part,windows[0])(base,Number(end-base)),base,true);
      save("copy","tier"+tier+"-"+base.toString(16),c.compile(entries,262144n,
        {tier,shared:VERSIONED_LOCKS,paged:true,relocate:true,deopt:true}));
    }
  }
}
function verifyChannels({part,windows}){
  for(const w of windows){
    const at=views(part,w),ptr=a=>at(a,8).readBigUInt64LE();
    const bp=w.before[5],obj=ptr(bp+56n),index=ptr(bp+32n),stream=ptr(ptr(bp+16n)+96n);
    const n=at(obj+52n,1)[0],offset=at(stream,4).readUInt32LE(),width=at(obj+58n,1)[0];
    assert([2,4].includes(n));
    const lane=[0n,8n].map(d=>ptr(w.before[12]+d)+4n*index);
    lane.forEach((p,j)=>buf.set(at(p,n*2),j*8));
    buf.set(at(w.before[13],n*4),16);
    buf.set(at(ptr(stream+8n),offset+width>8?2:1),32);
    assert.equal(BigInt(model.channels(n,offset,width)),w.expected.frame[0]);
    lane.forEach((p,j)=>assert.deepEqual(buf.subarray(j*8,j*8+n*2),at(p,n*2,true)));
  }
  return windows.length;
}
function verifyScan({part,windows}){
  let count=0;
  for(const w of windows){
    const at=views(part,w),n=w.lengths.length;
    for(let i=0;i<n;i++)buf.set(at(w.before[11]+BigInt(40*i+24),8),40*i+24);
    const result=model.scan(n,w.before[3]);
    assert.equal(w.before[11]+BigInt(40*result),w.expected.frame[11]);
    count+=n;
  }
  return count;
}
for(const {name,recording,lengths,sites,control=name,owner} of [
  ...a01Loops.map(c=>({...c,recording:"a01-diag15-b/segments/"+c.id})),
  ...a01Calls,
  {name:"scan",recording:"ht13cap5/segments/010",lengths:[7]},
  {name:"field",recording:"htcap52/segments/016"},
]){
  const sample=trace(recording);
  const info=manifest.cases[name]={recording,control,modules:{}};
  const emit=(key,b)=>save(name,key,b);
  const direct=context=>calculation(control)({...context,saveCalculation(text){
    writeFileSync(path(name+"-control.wat"),text);
  }});
  // Collect baseline modules also emitted during preparation, before the
  // replay driver selects a smaller set to measure. Restore the hook on error.
  const compile=Compiler.prototype.compile;
  const seen=new Map();
  Compiler.prototype.compile=function(entries,max,opts){
    const bytes=compile.call(this,entries,max,opts);
    if(opts?.tier===1 && bytes instanceof Uint8Array && !seen.has(digest(bytes))){
      seen.set(digest(bytes),bytes);
    }
    return bytes;
  };
  try{
    const result=name==="field"?benchCalls(mod,sample,{...timed,mode:"shared",caller:0xeeb77an,target:0xee7830n,consumer:0xeeb7ban,via:0xeeb790n,shareWith:0xeeb650n,control:direct,save:emit,inspect:verifyChannels}):
      lengths?benchCycles(mod,sample,{...(name==="scan"?timed:options),groups:owner?groups:undefined,lengths,mode:name==="scan"?"shared":"exclusive",limit:128,extra:direct,inspect:name==="scan"?verifyScan:undefined,
      save:rows=>Object.entries(rows).forEach(([key,bytes])=>emit(key,bytes))}):
      benchCalls(mod,sample,{...options,mode:"shared",abi:"adaptive",...sites,control:direct,save:emit});
    assert.equal(digest(assemble(readFileSync(path(name+"-control.wat"),"utf8"))),
      info.modules[control].sha256,name+" control source");
    const pages=lengths?result.tier1.map(t=>seen.get(t.sha256)):[...seen.values()];
    pages.forEach((bytes,i)=>emit("tier1-"+(i+1),bytes));
    if(name==="field"||name==="scan"){
      info.timing=result.timings.map(({mode,median,mad})=>({mode,median,mad}));
      info.ratio=name==="field"?result.results.find(r=>r.name==="groupValues").ratio:result.gap.baseline.tier3.ratio;
    }
    info.trips=result.trips;
    info.head=result.head;
    info.inspection=result.inspection;
    console.log(name,result.trips,Object.keys(info.modules));
  }finally{Compiler.prototype.compile=compile;}
}
writeFileSync(path("manifest.json"),JSON.stringify(manifest,null,2)+"\n");
