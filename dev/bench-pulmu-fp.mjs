// SPDX-License-Identifier: MIT
// Compare the arithmetic helpers included in two complete execution engines.
// The guest frame, memory translation and instruction dispatch are excluded.
import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {createHash} from "node:crypto";
import {writeFileSync} from "node:fs";
import {parseArgs} from "node:util";
import {Compiler} from "../pulmu/runtime/js/compiler.mjs";
import {bindEngine} from "../pulmu/runtime/js/engine.mjs";
import {readPe32Compiler} from "../pulmu/bench/pe32.mjs";
import {summary} from "../pulmu/bench/gap.mjs";

const {values:o,positionals}=parseArgs({allowPositionals:true,options:{
  before:{type:"string"},after:{type:"string"},out:{type:"string"},help:{type:"boolean"},
  rounds:{type:"string",default:"15"},repeats:{type:"string",default:"128"},
  checks:{type:"string",default:"10000"},seed:{type:"string",default:"0xfa72a1c"},
}});

// Every descriptor and operand occupies eight bytes. Read all 1024 rows
// from a private memory and consume both words without a JS crossing.
function assemble() {
  const input=`(module
  (import "eng" "fp" (func $calc (param i32 i64 i64 i64 i64 i64) (result i64)))
  (import "eng" "fpMeta" (func $meta (result i64)))
  (memory (export "data") 1)
  (func (export "time") (param $rounds i32) (param $length i32) (result i64)
    (local $p i32) (local $a i64) (local $b i64)
    (loop $round
     (local.set $p (i32.const 0))
     (loop $again
      (local.set $a (i64.add (local.get $a) (call $calc
        (i32.load (local.get $p)) (i64.load offset=8 (local.get $p))
        (i64.load offset=16 (local.get $p)) (i64.load offset=24 (local.get $p))
        (i64.load offset=32 (local.get $p)) (i64.load offset=40 (local.get $p)))))
      (local.set $b (i64.add (local.get $b) (call $meta)))
      (br_if $again (i32.lt_u (local.tee $p (i32.add (local.get $p) (i32.const 48))) (local.get $length))))
     (br_if $round (local.tee $rounds (i32.sub (local.get $rounds) (i32.const 1)))))
    (i64.xor (local.get $a) (i64.rotl (local.get $b) (i64.const 23)))))`;
  return new WebAssembly.Module(execFileSync("wat2wasm",["-","-o","-"],{input,windowsHide:true}));
}

const top=1n<<63n,all=top*2n-1n;
const ext=0,f32=1,f64=2,i32=4;
const code=(op,left,right,dst,sse=false)=>op|(left<<5)|(right<<8)|(dst<<11)|(sse?16384:0);
const copy=(from,to,sse=false)=>code(0,from,from,to,sse);
const single=0x7fn,normal=0x1f80n;
const modes=["load-store","arithmetic","memory","compare","integer","extended","x87-edge",
  "sse32","sse64","convert","sse-edge","x87-mixed","x87-double","x87-product","x87-quotient","x87-directed"];
if(o.help) {
  console.log("node dev/bench-pulmu-fp.mjs --before DIR_OR_WASM --after DIR_OR_WASM"+
    " [--rounds N --repeats N --checks N --seed N --out FILE] [CASE...]\n"+
    "Compare result bits and exception metadata, then time Wasm calls. Requires wat2wasm.\n"+
    "Cases: "+modes.join(", "));
  process.exit(0);
}
if(!o.before || !o.after) throw Error("Expected --before and --after builds");
const config=Object.fromEntries(["rounds","repeats","checks","seed"].map(k=>[k,Number(o[k])]));
for(const [k,v] of Object.entries(config))
  assert.ok(Number.isInteger(v) && v>=(k==="seed"?0:1) && v<=(k==="seed"?0xffffffff:0x7fffffff),k);
const selected=positionals.length?positionals:modes;
for(const name of selected) assert.ok(modes.includes(name),"Unknown case "+name);

function inputs(name,seed) {
  const rand=(n=2**32)=>Math.floor(((seed=(Math.imul(seed,1664525)+1013904223)>>>0)/2**32)*n);
  const pick=xs=>xs[rand(xs.length)];
  const word=()=>BigInt(rand())<<32n|BigInt(rand());
  const mantissa=()=>top|BigInt(rand(1<<23))<<40n;
  const exact64=()=>top|((word()<<11n)&all);
  const exponent=()=>BigInt(16383+rand(31)-15+rand(2)*32768);
  const float=()=>BigInt(rand(2)*2**31+(rand(31)+112)*2**23+rand(1<<23));
  const double=()=>(word()&0x800fffffffffffffn)|(BigInt(rand(61)+993)<<52n);
  const edge=()=>pick([0n,1n,0x7ff0000000000000n,0x7f800000n,0x7fffffffn,0x007fffffn,0x80000000n,
    top,all,mantissa(),word(),double(),float()]);
  const special=()=>BigInt(pick([0,1,32766,32767,rand(32768)])|rand(2)<<15);
  return ()=>{
    switch(name) {
      case "load-store": return pick([
        [copy(f32,ext),float(),0n,0n,0n,single],[copy(ext,f32),mantissa(),exponent(),0n,0n,single],
        [copy(f64,ext),double(),0n,0n,0n,single],[copy(ext,f64),mantissa(),exponent(),0n,0n,single]]);
      case "arithmetic": return [1+rand(5),mantissa(),exponent(),mantissa(),exponent(),single];
      case "x87-directed": {
        const op=1+rand(5),cw=pick([0x47fn,0x87fn,0xc7fn]);
        const operand=rand(2)?mantissa:exact64;
        return [op,operand(),exponent(),operand(),exponent(),cw];
      }
      case "memory": return [code(1+rand(4),ext,f32,ext),mantissa(),exponent(),float(),0n,single];
      // The register holds all 53 bits of a normal binary64 input.
      // Exercise both orders of the m64real operand and keep the
      // inverse-product cases separate from the arithmetic mix.
      case "x87-mixed": case "x87-double": {
        const op=1+rand(5),cw=name==="x87-mixed"?single:0x27fn;
        if(op===5||rand(3)===0)return [op,exact64(),exponent(),exact64(),exponent(),cw];
        if(rand(2))return [code(op,ext,f64,ext),exact64(),exponent(),double(),0n,cw];
        return [code(op,f64,ext,ext),double(),0n,exact64(),exponent(),cw];
      }
      case "x87-product": return [3,exact64(),exponent(),exact64(),exponent(),0x27fn];
      case "x87-quotient": return [rand(2)?4:5,exact64(),exponent()&0x7fffn,exact64(),exponent(),0x27fn];
      case "compare": return [6+rand(2),mantissa(),exponent(),mantissa(),exponent(),single];
      case "integer": return [code(rand(2)*8,ext,ext,i32),mantissa(),exponent(),0n,0n,single|BigInt(rand(4)<<10)];
      case "extended": return [1+rand(5),top|word(),exponent(),top|word(),exponent(),pick([0x37fn,0x27fn])];
      case "x87-edge": {
        const d=pick([1,2,3,4,5,6,7,8|(i32<<11),copy(f32,ext),copy(f64,ext),
          copy(ext,f32),copy(ext,f64),copy(ext,3),copy(ext,i32),copy(ext,5),copy(ext,7),copy(7,ext),
          20,21,copy(3,ext),copy(i32,ext),copy(5,ext)]);
        return [d,edge(),special(),edge(),special(),BigInt(rand(4096))];
      }
      case "sse32": return [code(1+rand(5),f32,f32,f32,true),float(),0n,float(),0n,normal];
      case "sse64": return [code(1+rand(5),f64,f64,f64,true),double(),0n,double(),0n,normal];
      case "convert": return pick([
        [copy(i32,f64,true),BigInt(rand()),0n,0n,0n,normal],[copy(i32,f32,true),BigInt(rand()),0n,0n,0n,normal],
        [copy(f32,f64,true),float(),0n,0n,0n,normal],[copy(f64,f32,true),double(),0n,0n,0n,normal]]);
      case "sse-edge": {
        const src=1+rand(2),op=rand(9);
        const dst=op===8?i32:op?src:pick([f32,f64,i32,5]);
        return [code(op,src,src,dst,true),edge(),0n,edge(),0n,BigInt(rand(65536))];
      }
    }
  };
}

const loop=assemble(),sha=bytes=>createHash("sha256").update(bytes).digest("hex");
const report={config,node:process.version,v8:process.versions.v8,builds:[],cases:[]};
const engines=["before","after"].map(name=>{
  const bytes=readPe32Compiler(o[name]);
  const engine=Compiler.execution(new WebAssembly.Module(bytes));
  report.builds.push({name,sha256:sha(bytes)});
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const eng=bindEngine(engine,{memory,page:()=>-1n},{shared:2});
  const {data,time}=new WebAssembly.Instance(loop,{eng}).exports;
  return {eng,time,words:new BigUint64Array(data.buffer)};
});

for(const name of selected) {
  // Keep a case independent of the ordering and size of the suite.
  const seed=(config.seed+modes.indexOf(name)*0x9e3779b9)>>>0;
  const next=inputs(name,seed);
  const count=1024,length=count*48;
  const [a,b]=engines.map(e=>e.eng);
  const checks=Math.max(count,config.checks);
  for(let i=0;i<checks;i++) {
    const args=next();
    const lo=a.fp(...args),hi=a.fpMeta(),other=b.fp(...args),meta=b.fpMeta();
    if(lo!==other || hi!==meta)
      throw Error(`${name} seed=${seed} row=${i} (${args}) ${lo},${hi} vs ${other},${meta}`);
    if(i<count) for(const e of engines) e.words.set(args.map(BigInt),i*6);
  }
  const input=sha(new Uint8Array(engines[0].words.buffer,0,length));
  // Alternate the outside pair. Each build incurs the same number of calls.
  const ns=[[],[]],ratio=[];
  let expected;
  for(let round=-3;round<config.rounds;round++) {
    const elapsed=[0,0];
    for(const id of round&1?[1,0,0,1]:[0,1,1,0]) {
      const {time}=engines[id];
      const start=performance.now();
      const result=time(config.repeats,length);
      elapsed[id]+=performance.now()-start;
      expected??=result;
      assert.equal(result,expected,name);
    }
    if(round<0) continue;
    for(const id of [0,1]) ns[id].push(elapsed[id]*1e6/(2*count*config.repeats));
    ratio.push(elapsed[1]/elapsed[0]);
  }
  const comparison=summary(ratio),cost=ns.map(summary);
  console.log(name,checks,cost.map(t=>t.median.toFixed(2)).join("/"),"ns",
    comparison.median.toFixed(3),"±",comparison.mad.toFixed(3));
  report.cases.push({name,seed,input,count,checks,ns,cost,ratio:comparison});
}
if(o.out) writeFileSync(o.out,JSON.stringify(report,null,2)+"\n");
