// SPDX-License-Identifier: MIT
// Count the actual frame slots touched by generated bodies on a separate
// replay. Sparse prologues and conditional spills need not touch every
// slot in the module layout. No probes run during the timing samples.
import {LOCK,FRAME_BYTES} from "../runtime/js/flat.mjs";
import {customSection} from "../runtime/js/build.mjs";
import {assemble} from "./cycle.mjs";
import {disassemble} from "./costs.mjs";

// memoryFor reserves the first 64 KiB. The cache, stripes, epoch and
// permission table end below 32 KiB. Two private histograms of 64-bit
// counters occupy the next 2 KiB. The frame itself starts at zero.
const start=32768;
const helper=`(func $slot (param $addr i64) (param $offset i64) (param $width i64)
    (param $bank i64) (result i64) (local $at i64) (local $end i64)
  (if (i64.lt_u (local.get $addr) (i64.const ${LOCK*8}))
    (then
      (local.set $at (i64.add (local.get $addr) (local.get $offset)))
      (local.set $end (i64.add (local.get $at) (local.get $width)))
      (local.set $at (i64.and (local.get $at) (i64.const -8)))
      (loop $each
        (if (i64.lt_u (local.get $at) (i64.const ${LOCK*8}))
          (then
            (i64.store (i64.add (local.get $bank) (local.get $at))
              (i64.add (i64.load (i64.add (local.get $bank) (local.get $at))) (i64.const 1)))
            (local.set $at (i64.add (local.get $at) (i64.const 8)))
            (br_if $each (i64.lt_u (local.get $at) (local.get $end))))))))
  (local.get $addr))`;

function instrument({wasm,module}) {
  const lines=disassemble(wasm);
  const locals=["i32","i64","f32","f64","v128"].map(t=>"(local $probe"+t+" "+t+")").join(" ");
  const code=lines.map(line=>{
    if (line.startsWith("(func ")) return line+"\n"+locals;
    const access=/^(i32|i64|f32|f64|v128)\.(?:atomic\.)?(load|store)(\d+)?/.exec(line);
    if (!access) return line;
    if (line.includes("_lane")) throw Error("Unsupported lane probe");
    const [,type,op,bits]=access;
    const width=/x\d+_[us]/.test(line)?8:Number(bits??type.slice(1))/8;
    const offset=/offset=(\d+)/.exec(line)?.[1]??"0";
    const write=op==="store";
    const address="i64.const "+offset+"\ni64.const "+width+"\ni64.const "+
      (write?start+FRAME_BYTES:start)+"\ncall $slot\n";
    return (write?"local.set $probe"+type+"\n"+address+"local.get $probe"+type+"\n":address)+line;
  });
  // Preserve linked entry indices. Losing the section would turn an
  // indexed transfer into a PC lookup even on the same dispatch plan.
  const metadata=["pulmu:layout","pulmu:advice"].flatMap(key=>
    WebAssembly.Module.customSections(module,key).map(data=>customSection(key,Buffer.from(data))));
  const bytes=assemble(code.join("\n").slice(0,-1)+"\n"+helper+")");
  return new WebAssembly.Module(Buffer.concat([bytes,...metadata]));
}

export function probeSlots(ids,run,windows,audit) {
  const modules=new WeakMap();
  return ids.map((id,index)=>{
    const plan=id.prepare();
    const prepare=()=>({...plan,observe(bytes,wide,max,offer,...rest) {
      return plan.observe(bytes,wide,max,body=>{
        if (!modules.has(body.module)) modules.set(body.module,instrument(body));
        offer({...body,module:modules.get(body.module)});
      },...rest);
    }});
    const cpu=run({...id,prepare},true);
    const bins=new BigUint64Array(cpu.cycle.frame.buffer,start,FRAME_BYTES/4);
    bins.fill(0n);
    if (windows===null) cpu.pass(); // Full recording, including external writes.
    else for (const w of windows) cpu.window(w,w.budget,w.expected,1);
    const m=cpu.metrics();
    for (const field of ["calls","jit","tier2","repairs","misses","shortBudget","inputs","outputs"])
      if (m[field]!==audit[index][field]) throw Error(id.name+" probe changed "+field);
    const reads=Array.from(bins.subarray(0,LOCK),Number);
    const writes=Array.from(bins.subarray(FRAME_BYTES/8,FRAME_BYTES/8+LOCK),Number);
    const total=a=>a.reduce((sum,n)=>sum+n,0);
    if (!total(reads) || !total(writes)) throw Error("Missing frame probes");
    return {mode:id.name,loads:total(reads),stores:total(writes),reads,writes};
  });
}
