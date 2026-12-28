// SPDX-License-Identifier: MIT
// Diagnostic calculations for immutable recordings only. Nothing here
// installs code on a guest or accepts live mappings or callbacks.
import {readFileSync} from "node:fs";
import {FCW, FSW, FTW, MXCSR, XMM} from "../runtime/js/flat.mjs";
import {sameState} from "./replay.mjs";
import {assemble, directMemory} from "./cycle.mjs";

const calculations={
  plane:{wide:false,lengths:[58,79],reads:{planes:4,plane:16,position:12,motion:12,objects:4,index:4},writes:{stack:144}},
  stereo:{wide:true,lengths:[155],reads:{stepWord:8,pcm:8},writes:{phaseWord:8,output:32}},
  scan:{wide:true,lengths:[7],reads:{record:8},writes:{}},
};
const source=name=>readFileSync(new URL("./"+name+".wat",import.meta.url),"utf8");
const normal=x=>Number.isFinite(x) && (x===0 || Math.abs(x)>=2**-126);
function checked(op) {
  return (a,b)=>{
    const x=op(a,b);
    if (![a,b,x,Math.fround(x)].every(normal)) throw Error("Outside normal finite single precision");
    return Math.fround(x);
  };
}

// Prove the bias on *each* access before replacing an import with an
// addition. A slot spanning multiple physical runs gets a page select.
// No data, condition outcome or result is embedded in the timed function.
function addressProof(part,pages,layout) {
  const slots=[],imports={};
  for (const [name,size] of Object.entries({...layout.reads,...layout.writes})) {
    const rights=name==="output"?2:Object.hasOwn(layout.writes,name)?3:1;
    const bases=new Map();
    slots.push({name,size,rights,bases});
    imports[name]=va=>{
      const base=va&-4096n;
      const row=part.map.get(base);
      if (!row || (row.rights&rights)!==rights || va+BigInt(size)>base+4096n)
        throw Error("Unproven range for "+name+" at "+va.toString(16));
      const bias=BigInt(pages[row.index].byteOffset)-base;
      bases.set(base,bias);
      return va+bias;
    };
  }
  function direct({name,bases}) {
    let body="unreachable";
    if (bases.size) {
      const [[,first],...others]=bases;
      let value="(i64.const "+first+")";
      for (const [base,bias] of others) if (bias!==first) {
        value="(select (i64.const "+bias+") "+value+
          " (i64.eq (i64.and (local.get 0) (i64.const -4096)) (i64.const "+base+")))";
      }
      body="(i64.add (local.get 0) "+value+")";
    }
    return "(func $"+name+" (param i64) (result i64) "+body+")";
  }
  return {slots,imports,direct};
}

function compute(context,name,layout) {
  const {module,part,wide,mode,head,site,windows,save}=context;
  if (layout.wide!==wide || !windows.every(w=>w.lengths.every(n=>layout.lengths.includes(n))))
    throw Error("Unexpected architecture or cycle length for "+name);
  const data=directMemory(module,part,wide,mode);
  const {env,pages,maximum,frame}=data;
  const proof=addressProof(part,pages,layout);
  const body=source(name);
  const spec=[];
  if (name==="plane") {
    for (const {before,entry} of windows) {
      if ((before[FCW]&0xf3fn)!==0x3fn || (before[FSW]&0x38a0n)!==32n ||
          before[FTW]!==0xffffn || part.pcs[entry+13]!==head+21n)
        throw Error("Expected masked, nearest 24-bit x87, empty stack and sticky precision");
    }
    spec.push("(global $site i32 (i32.const "+site+"))",
      "(global $return i32 (i32.const "+(head+21n)+"))",source("sub32"));
  }
  if (name==="stereo") {
    for (const {before} of windows) {
      if (before[MXCSR]!==0x1fa0n || before[XMM+26]!==0x3f800000n || before[XMM+27]!==0n)
        throw Error("Expected default rounding, sticky precision and a scalar unit vector");
    }
    spec.push(source("sub32"));
  }
  function make(imported) {
    const addresses=proof.slots.map(s=>imported ?
      '(import "verify" "'+s.name+'" (func $'+s.name+' (param i64) (result i64)))':proof.direct(s));
    const arithmetic=["mul","sum"].map(op=>imported ?
      '(import "verify" "'+op+'" (func $'+op+' (param f32 f32) (result f32)))':
      '(func $'+op+' (param f32 f32) (result f32) (f32.'+(op==="mul"?"mul":"add")+' (local.get 0) (local.get 1)))');
    return assemble(['(module (import "env" "memory" (memory i64 1 '+maximum+' shared))',
      ...addresses,...arithmetic,...spec,body,')'].join("\n"));
  }
  const verify={...proof.imports,mul:checked((a,b)=>a*b),sum:checked((a,b)=>a+b)};
  const validator=new WebAssembly.Instance(new WebAssembly.Module(make(true)),{env,verify}).exports.f;
  for (const w of windows) {
    data.reset(w);
    const retired=validator(0n,0n,0n,0n,w.budget);
    sameState({retired,frame,pages},w.expected,name+" validator @"+w.entry);
  }
  const bytes=make(false);
  save?.({[name]:bytes});
  const start=performance.now();
  const f=new WebAssembly.Instance(new WebAssembly.Module(bytes),{env}).exports.f;
  return {...data,name,installMs:performance.now()-start,bytes:bytes.length,
    run:budget=>f(0n,0n,0n,0n,budget)};
}

export function calculation(name) {
  if (!Object.hasOwn(calculations,name)) throw Error("Unknown cycle calculation");
  return context=>[compute(context,name,calculations[name])];
}
