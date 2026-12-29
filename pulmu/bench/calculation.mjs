// SPDX-License-Identifier: MIT
// Diagnostic calculations for immutable recordings only. Nothing here
// installs code on a guest or accepts live mappings or callbacks.
import {execFileSync} from "node:child_process";
import {readFileSync} from "node:fs";
import {FCW, FSW, FTW, MXCSR, XMM} from "../runtime/js/flat.mjs";
import {sameState} from "./replay.mjs";
import {assemble, directMemory, summary} from "./cycle.mjs";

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

// Supply only data and layout to a separately compiled local control.
// The synchronous pipe holds private snapshots in memory, never a
// reusable native module from a recording or a trace-specified command.
function nativeControl(file,name,context,proof,{rounds,warmup,repeats}) {
  const {head,site,windows,part}=context;
  const trips=windows.reduce((n,w)=>n+w.lengths.length,0);
  const size=part.pages.length*4096;
  if (size*windows.length>128*1024*1024) throw Error("Native cycle input too large");
  const chunks=[];
  const word=n=>{ const b=Buffer.alloc(4); b.writeUInt32LE(n); chunks.push(b); };
  const wide=n=>{ const b=Buffer.alloc(8); b.writeBigUInt64LE(BigInt.asUintN(64,n)); chunks.push(b); };
  const kind={plane:1,scan:2,stereo:3}[name];
  for (const n of [0x504d4301,kind,windows.length,trips,size,rounds,repeats,warmup,
    kind===1?Number(site):0,kind===1?Number(head+21n):0,proof.slots.length]) word(n);
  for (const {bases} of proof.slots) {
    word(bases.size);
    for (const base of bases.keys()) {
      wide(base>>12n);
      wide(BigInt(part.map.get(base).index*4096)-base);
    }
  }
  for (const {budget,before,expected,pages} of windows) {
    word(Number(budget));
    chunks.push(Buffer.from(before.buffer,before.byteOffset,before.byteLength),
      Buffer.from(expected.frame.buffer,expected.frame.byteOffset,before.byteLength));
    for (const {initial} of pages) chunks.push(initial);
    chunks.push(...expected.pages);
  }
  const output=execFileSync(file,[],{input:Buffer.concat(chunks),windowsHide:true,encoding:"utf8"});
  const result=JSON.parse(output);
  if (result.ns.length!==rounds) throw Error("Incomplete native timing");
  return {...result,...(rounds && summary(result.ns))};
}

// Retain the same arithmetic and final frame. Change only whether
// flags and popped x87 registers are materialized at every backedge.
// Work on the independent reference kernel, never on a guest module.
function publication(source,flags,late) {
  function replace(a,b) {
    if (source.split(a).length!==2) throw Error("Unexpected plane kernel");
    source=source.replace(a,()=>b);
  }
  const latch="    (local.set $used (i64.add (local.get $used) (local.get $steps)))";
  const compare="(call $sub32 (local.get $index) (i32.const -1))";
  if (flags) {
    replace("  "+compare+"\n","");
    replace(latch,"    "+compare+"\n"+latch);
  }
  if (late) {
    const local="  (local $steps i64)";
    replace(local,"  (local $saved f32) (local $dirty i32)\n"+local);
    replace("(call $extended (i64.const 656) (local.get $z))",
      "(local.set $dirty (i32.const 1)) (local.set $saved (local.get $z))");
    const two="    (call $extended (i64.const 672) (local.get $value))\n"+
      "    (call $extended (i64.const 688) (local.get $value))";
    replace(two,"");
    const exit="  (i64.store (i64.const 0) (i64.extend_i32_u (local.get $a)))";
    replace(exit,"  (if (local.get $dirty) (then (call $extended (i64.const 656) (local.get $saved))))\n"+
      two+"\n"+exit);
  }
  return source;
}

function compute(context,name,layout,file,exposure) {
  const {module,part,wide,mode,head,site,windows,save}=context;
  if (layout.wide!==wide || !windows.every(w=>w.lengths.every(n=>layout.lengths.includes(n))))
    throw Error("Unexpected architecture or cycle length for "+name);
  const data=directMemory(module,part,wide,mode);
  const {env,pages,maximum,frame}=data;
  const proof=addressProof(part,pages,layout);
  const body=exposure?publication(source(name),exposure.flags,exposure.late):source(name);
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
  const label=exposure?.label??name;
  save?.({[label]:bytes});
  const start=performance.now();
  const f=new WebAssembly.Instance(new WebAssembly.Module(bytes),{env}).exports.f;
  return {...data,name:label,reference:!exposure,image:bytes,native:file && (options=>nativeControl(file,name,context,proof,options)),
    installMs:performance.now()-start,bytes:bytes.length,
    run:budget=>f(0n,0n,0n,0n,budget)};
}

export function calculation(name,file,exposure=false) {
  if (!Object.hasOwn(calculations,name)) throw Error("Unknown cycle calculation");
  return context=>{
    const rows=[compute(context,name,calculations[name],file)];
    if (exposure && name==="plane") for (const option of [
      {label:"eachFlags",flags:true},{label:"lateX87",late:true},{label:"eachFlagsLateX87",flags:true,late:true},
    ]) rows.push(compute(context,name,calculations[name],undefined,option));
    return rows;
  };
}
