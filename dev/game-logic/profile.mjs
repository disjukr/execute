// SPDX-License-Identifier: MIT
// Offline only. Profiles and exact replay inputs are distinct observations.
import {readFileSync,writeFileSync} from "node:fs";
import {readBodyTimes} from "../pulmu-body-times.mjs";
import {createHash} from "node:crypto";
import {join} from "node:path";
import assert from "node:assert/strict";
import {decodeRecording,describePart} from "../../pulmu/bench/interval.mjs";
import {assemble,benchCycles,summary} from "../../pulmu/bench/cycle.mjs";
import {benchCalls} from "../../pulmu/bench/direct-calls.mjs";
import {calculation} from "../../pulmu/bench/calculation.mjs";
import {recordedLoop} from "../../pulmu/bench/call-loop.mjs";
import {buildPulmuCompiler} from "../../pulmu/runtime/js/build.mjs";
import {decompose} from "../../pulmu/bench/costs.mjs";
import {bind} from "../../pulmu/bench/replay.mjs";

const root=process.argv.slice(2).find(x=>!x.startsWith("--"))??"build/tiers";
const hashes={};
function read(name){
  const bytes=readFileSync(join(root,name+".json"));
  hashes[name]=createHash("sha256").update(bytes).digest("hex");
  return JSON.parse(bytes);
}

const bytes=buildPulmuCompiler();
const module=new WebAssembly.Module(bytes);
const options={rounds:41,warmup:512,repeats:128};
const data={compiler:createHash("sha256").update(bytes).digest("hex"),v8:process.versions.v8,hashes,options};
function profile(name){
  const {entries,fromMs,toMs}=readBodyTimes(read(name));
  const total=entries.reduce((n,t)=>n+t.estimatedMs,0);
  const top=entries.slice().sort((a,b)=>b.estimatedMs-a.estimatedMs).slice(0,15)
    .map(({pc,image,thread,tier,samples,estimatedMs})=>({pc:Number(pc).toString(16),image,thread,tier,samples,estimatedMs,share:100*estimatedMs/total}));
  const byImage={};
  for(const e of entries) {
    const image=e.image?.toLowerCase()??"unknown";
    byImage[image]=(byImage[image]??0)+100*e.estimatedMs/total;
  }
  return {fromMs,toMs,total,byImage,top};
}
data.tm=profile("a01-votestr418/pulmu-drive-costs");
data.ht=profile("htvotestr418/round-1/engine-b/pulmu-board-costs");
const groups=recordedLoop(read("a01-wide63tr/pulmu"),0x9cc130n,0x9cec2bn);
const source=readFileSync(new URL("trackmania.wat",import.meta.url),"utf8").trimEnd();
// Inline the loop in the same module so no JS crossing is charged per predicate.
const kernel=source.slice(0,-1).replace('(func (export "plane")','(func $plane (export "plane")')+`
  (func (export "batch") (param $end i32) (param $reps i32) (result i32)
    (local $i i32) (local $sum i32)
    (loop $repeat
      (local.set $i (i32.const 0))
      (loop $row
        (local.get $sum)
        (call $plane (local.get $i) (i32.add (local.get $i) (i32.const 16))
                     (i32.add (local.get $i) (i32.const 28)))
        drop
        i32.add
        local.set $sum
        (br_if $row (i32.lt_u (local.tee $i (i32.add (local.get $i) (i32.const 40))) (local.get $end))))
      (br_if $repeat (local.tee $reps (i32.sub (local.get $reps) (i32.const 1)))))
    (local.get $sum)))`;
const tm=new WebAssembly.Instance(new WebAssembly.Module(assemble(kernel))).exports;
function verify({part,desc,windows,mode}){
  const step=bind(module,part,false,-1,desc,false,mode).cursor();
  const out=new Uint8Array(tm.memory.buffer),counts=[0,0,0];
  let prev=-1,offset=0;
  for(const w of windows){
    let at=w.entry;
    for(const length of w.lengths){
      for(const index of part.inputs.keys()) if(index>prev && index<at) step(index);
      const {frame,pages}=step(at);
      prev=at;
      function view(addr,n){
        const page=pages[part.map.get(addr&-4096n).index];
        const i=Number(addr&4095n);
        assert(i+n<=4096);
        return page.subarray(i,i+n);
      }
      const word=a=>BigInt(view(a,4).readUInt32LE());
      const sp=frame[4];
      const plane=word(frame[1]+20n)+32n*word(sp+12n);
      out.set(view(plane,16),offset);
      out.set(view(word(sp+4n),12),offset+16);
      if(length!==58) out.set(view(word(sp+8n),12),offset+28);
      const [branch]=tm.plane(offset,offset+16,length===58?65536:offset+28);
      offset+=40;
      assert.equal(branch,length===58?0:length===79?1:2);
      counts[branch]++;
      at+=length;
    }
    assert.equal(at,w.end);
  }
  const reps=8192,expected=(counts[1]+2*counts[2])*reps;
  assert(offset>0);
  for(let i=0;i<10;i++) assert.equal(tm.batch(offset,reps),expected);
  const ns=Array.from({length:41},()=>{
    const start=performance.now();
    const actual=tm.batch(offset,reps);
    const elapsed=performance.now()-start;
    assert.equal(actual,expected);
    return elapsed*1e6/(reps*offset/40);
  });
  return {counts,planeOnlyNs:summary(ns)};
}
const drive=id=>read("a01-diag15-b/segments/"+id);
if(process.argv.includes("--predicates")){
  const previous=JSON.parse(readFileSync("build/game-logic-costs.json"));
  assert.equal(previous.compiler,data.compiler);
  for(const [name,id] of [["triangle","020"],["plane","022"]]){
    const {parts:[part],wide}=decodeRecording(drive(id));
    const file="a01-diag15-b/segments/"+id;
    assert.equal(hashes[file],previous.hashes[file]);
    const inspection=verify({part,desc:describePart(part,wide),mode:"exclusive",windows:previous[name].ranges});
    console.log(name,inspection);
  }
  process.exit(0);
}
for(const [name,id,lengths] of [["triangle","020",[58,117,340,341,346,347,352,353]],["plane","022",[58,79]]]){
  data[name]=benchCycles(module,drive(id),{...options,groups,lengths,mode:"exclusive",limit:128,extra:calculation(name,undefined,true),costs:decompose(name),inspect:verify});
}
data.bounds=benchCalls(module,drive("022"),{...options,mode:"exclusive",caller:0x569a20n,target:0x9b73d0n,consumer:0x569a92n,shareWith:0x9cec52n,shareReturn:0x9cec60n,prepared:true,control:calculation("bounds")});
data.field=benchCalls(module,read("htcap52/segments/016"),{...options,mode:"shared",caller:0xeeb77an,target:0xee7830n,consumer:0xeeb7ban,via:0xeeb790n,shareWith:0xeeb650n,prepared:true,control:calculation("field")});
writeFileSync("build/game-logic-costs.json",JSON.stringify(data,null,2)+"\n");
