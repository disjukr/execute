// SPDX-License-Identifier: MIT
// Diagnostic calculations for immutable recordings only. Nothing here
// installs code on a guest or accepts live mappings or callbacks.
import {execFileSync} from "node:child_process";
import {readFileSync} from "node:fs";
import {DATA_BASES, FCW, FSW, FTW, MXCSR, PC, XMM, readFlags} from "../runtime/js/flat.mjs";
import {sameState} from "./replay.mjs";
import {replayRights} from "./replay-memory.mjs";
import {fetchWindow} from "./interval.mjs";
import {assemble, directMemory, summary} from "./cycle.mjs";

const vectorSteps=[36,57,78,99,124,143];
const vectorInputs={box:12,radii:12,position:12,motion:12,factor:8};
const calculations={
  plane:{wide:false,lengths:[58,79],reads:{planes:4,plane:16,position:12,motion:12,objects:4,index:4},writes:{stack:144}},
  triangle:{wide:false,lengths:[58,79,117,340,341,346,347,352,353],
    reads:{planes:4,plane:28,position:12,motion:12,objects:4,index:4,points:4,vertex:12,bound:4,cutoff:8,scale:4},
    writes:{stack:144,scratch:32}},
  fpstatus:{wide:false,lengths:[53],reads:{},writes:{stackRange:60}},
  "object-call":{wide:false,lengths:[27,28],reads:{field:4},writes:{word:4,counter:4}},
  "tls-call":{wide:true,lengths:[11],reads:{importSlot:8,teb:8,tls:8},writes:{saved:8,error:4}},
  overlap:{wide:false,lengths:[25,40,55],reads:{boxData:24,queryData:24},writes:{words:8}},
  vector:{wide:false,lengths:vectorSteps,reads:vectorInputs,writes:{args:28}},
  bounds:{wide:false,lengths:vectorSteps.flatMap(n=>[n+54,n+56]),
    reads:{...vectorInputs,lower:12,upper:12,skip:4,child:4,count:4,root:4,nodes:4},writes:{args:28,outer:64}},
  sweep:{wide:false,lengths:vectorSteps.flatMap(n=>[n+16,n+17]),
    reads:{...vectorInputs,skip:4,count:4,nodes:4,kind:4},writes:{args:28}},
  field:{wide:true,lengths:[33,40,47,54,96,103,125,132],
    reads:{byte:1,dword:4,word:8,input:4},writes:{stack:152,sample:4}},
  stereo:{wide:true,lengths:[155],reads:{stepWord:8,pcm:8},writes:{phaseWord:8,output:32}},
  scan:{wide:true,lengths:[7],reads:{record:8},writes:{}},
  fill:{wide:false,lengths:[1],reads:{},writes:{fillPage:1}},
};
function specializeText(body,name,replacements) {
  for(const [key,value] of Object.entries(replacements)) {
    const marker="(; "+name+" "+key+" ;)";
    if (body.split(marker).length!==2) throw Error("Unexpected "+name+" kernel");
    body=body.replace(marker,()=>value);
  }
  return body;
}
function source(name,consumer=false,atCall=false,chain=false) {
  const read=file=>readFileSync(new URL("./"+file+".wat",import.meta.url),"utf8");
  if (name==="bounds") {
    const body=specializeText(read(chain?"bounds-chain":consumer?"bounds-call":"bounds"),"bounds",{transform:read("bounds-transform")});
    return [read("extended"),read("vector"),body].join("\n");
  }
  if (name==="vector" || name==="sweep") {
    const parts=[read("extended"),read("vector")];
    if (name==="vector") parts.push('(export "f" (func $vector))');
    else {
      parts.push(read("sweep"));
      parts.push(consumer?specializeText(read("sweep-call"),"sweep",{
        incoming:atCall?"":`(i64.store (i64.const 0) (i64.extend_i32_u
    (i32.ne (i32.wrap_i64 (global.get $firstPC)) (i32.add (global.get $head) (i32.const 4)))))`,
        result:atCall?"(i64.add (local.get $done) (i64.const 2))":"(local.get $done)",
      }):'(export "f" (func $sweep))');
    }
    return parts.join("\n");
  }
  return name==="plane" || name==="overlap"?read("extended")+"\n"+read(name):read(name);
}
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
  // Hoisted arguments must stay independent of stack stores, even
  // through a second mapping of the same physical page.
  let spills;
  for (const [name,size] of Object.entries({...layout.reads,...layout.writes})) {
    const rights=name==="output" || name==="fillPage"?2:Object.hasOwn(layout.writes,name)?3:1;
    const bases=new Map();
    slots.push({name,size,rights,bases});
    imports[name]=va=>{
      const base=va&-4096n;
      const row=part.map.get(base);
      if (!row || (replayRights(row)&rights)!==rights || va+BigInt(size)>base+4096n)
        throw Error("Unproven range for "+name+" at "+va.toString(16));
      const bias=BigInt(pages[row.index].byteOffset)-base;
      const host=va+bias;
      if (layout.writes.words) {
        if (name==="words") spills=host;
        else if (host<spills+8n && spills<host+BigInt(size)) throw Error("Aliased overlap scratch");
      } else if (layout.writes.outer) {
        if(name==="outer") spills=host;
        else if(name==="args" || name==="position" || name==="motion") {
          // The inner call owns the low 28 bytes of the outer
          // frame. Its two arguments are the following 24 bytes.
          const delta={args:0n,position:28n,motion:40n}[name];
          if(host!==spills+delta) throw Error("Unexpected bounds argument");
        } else if(host<spills+64n && spills<host+BigInt(size)) throw Error("Aliased bounds stack");
      } else if (layout.writes.args) {
        if (name==="args") spills=[[host,host+28n]];
        else if (spills.some(([lo,hi])=>host<hi && lo<host+BigInt(size)))
          throw Error("Vector input overlaps a spill");
      }
      if (layout.writes.scratch) {
        if (name==="stack") {
          const low=va-32n,previous=part.map.get(low&-4096n);
          if (!previous || (previous.rights&3)!==3 || (low&4095n)>4064n)
            throw Error("Unproven projection scratch");
          const scratch=BigInt(pages[previous.index].byteOffset)+(low&4095n);
          if (scratch<host+96n && host<scratch+32n) throw Error("Aliased projection stack");
          spills=[[scratch,scratch+32n],[host,host+96n]];
        } else if (name!=="scratch" && spills.some(([lo,hi])=>host<hi && lo<host+BigInt(size))) {
          throw Error("Projection input overlaps a spill");
        }
      }
      bases.set(base,bias);
      return host;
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

// Extend only the recorded-input kernel. Keep the short control's
// original Wasm bytes, including the stores used for boundary trials.
function projectedFace() {
  const code={
    locals:"(local $pos i64) (local $condition i64) (local $operand i64)",
    begin:"(block $rejected",
    capture:"(local.set $pos (local.get $v))",
    continue:`
      (call $intersect (local.get $s) (local.get $sp) (local.get $c)
        (local.get $p) (local.get $pos) (local.get $v) (local.get $distance) (local.get $value))
      (local.set $operand) (local.set $condition) (local.set $steps)
      (local.set $last (i64.const 138))
      (local.set $obj (i32.load offset=4 (local.get $s)))
      (br $rejected)`,
    finish:")",
    flags:"(select",address:"(select",
    condition:"(local.get $condition) (i64.le_u (local.get $steps) (i64.const 79)))",
    operand:"(local.get $operand) (i64.le_u (local.get $steps) (i64.const 79)))",
  };
  return source("triangle")+"\n"+specializeText(source("plane"),"triangle",code);
}

// Resolve operands from the relocated code in the recording. No
// machine code or guest data enters the test tree.
function operandAt(part,pc,prefix) {
  const base=pc&-4096n;
  const bytes=fetchWindow(part,base);
  const at=Number(pc-base);
  if(!bytes || !part.map.get(base)?.immutable || !prefix.every((byte,i)=>bytes[at+i]===byte))
    throw Error("Unexpected recorded projection instruction at "+pc.toString(16));
  return BigInt(bytes.readUInt32LE(at+prefix.length));
}

// Diagnostic templates cover one complete CALL, RET and result
// branch. Match the instructions, then read relocation operands
// from this immutable image, never from another run's addresses.
// Keep the monomorphic control unchanged. In a mixed window the real
// target chooses the field, live registers and retired instruction count.
function objectBody(paired) {
  const select=(first,second)=>paired?"(select "+second+" "+first+" (local.get $peer))":first;
  const field=select("(i32.const 36)","(i32.const 16)");
  const miss="(i32.ne (local.get $target) (global.get $callee))";
  return specializeText(source("object-call"),"object",{
    peer:paired?"(local $peer i32)":"",
    dispatch:paired?`(local.set $peer ${miss})
  (if (i32.and (local.get $peer) (i32.ne (local.get $target) (global.get $alternate)))
    (then unreachable))`:"(if "+miss+" (then unreachable))",
    lhs:field,rhs:field,
    reg0:select("(local.get $b)","(local.get $other)"),
    reg8:select("(local.get $obj)","(local.get $a)"),
    reg16:select("(local.get $a)","(local.get $b)"),
    cost:paired?"(i64.sub (global.get $cost) (i64.extend_i32_u (i32.shl (local.get $peer) (i32.const 1))))":"(global.get $cost)",
  });
}

function indirectLayout({part,windows,head,site,consumer,via,chain,alternate},tls) {
  const expect=(pc,pattern)=>{
    const base=pc&-4096n,bytes=fetchWindow(part,base),i=Number(pc-base);
    if (!part.map.get(base)?.immutable || !bytes ||
        bytes.subarray(i,i+pattern.length/2).toString("hex")!==pattern)
      throw Error("Unexpected indirect call sequence at "+pc.toString(16));
  };
  const spec=[];
  const binding=(name,n,type="i64")=>spec.push("(global $"+name+" "+type+" ("+type+".const "+n+"))");
  const word=(name,n)=>binding(name,n,"i32");
  const first=consumer===head+36n;
  const length=tls?11:first?28:27;
  if (via!==undefined || chain || (tls && alternate!==undefined) ||
      consumer!==head+(tls?8n:first?36n:34n) || windows.some(({lengths,entry,before})=>{
        const actual=part.pcs[entry+(tls?2:length-16)];
        const peer=alternate!==undefined && actual===alternate;
        const steps=peer?length-2:length;
        return (!peer && actual!==site) || lengths.length!==1 || lengths[0]!==steps ||
          part.pcs[entry]!==head || part.pcs[entry+steps-2]!==consumer ||
          (!tls && before.subarray(DATA_BASES,DATA_BASES+4).some(Boolean));
      }))
    throw Error("Expected a single indirect call through the result branch");
  if (tls) {
    const delta=operandAt(part,head,[0x8b,0xc8,0xff,0x15]);
    expect(site,"65488b042530000000c740680000000083f93f770b89c9488b84c880140000c3");
    expect(consumer,"4885c07418");
    binding("slot",BigInt.asUintN(64,consumer+BigInt.asIntN(32,delta)));
    binding("callee",site);
    binding("ret",consumer);
    binding("nonzero",consumer+5n);
    binding("zero",consumer+29n);
  } else {
    expect(head,first?"8b30":"8b08");
    binding("low",operandAt(part,head+2n,[0x83,0x05]));
    expect(head+8n,first?"018b068b4010":"018b118b5210");
    binding("high",operandAt(part,head+14n,[0x83,0x15]));
    expect(head+20n,first?"008d4c2420518d54242c52558bceffd0":"008d44241c508d44242c5056ffd2");
    expect(site,"8b51048b44240483ec083b500475658b51243b5024755d");
    expect(site+0x74n,"8b5424148b442410c70201000000c7000000000083c408c20c00");
    expect(consumer,first?"837c242000752f":"837c241c000f84ac000000");
    if (alternate!==undefined) {
      expect(alternate,"8b51048b4424043b500475268b51103b5010751e");
      expect(alternate+0x32n,"8b4c240c8b542408c70101000000c70200000000c20c00");
      word("alternate",alternate);
    }
    word("callee",site);
    word("ret",consumer);
    word("out",first?32:28);
    word("saveESI",Number(first));
    binding("zero",consumer+(first?7n:183n));
    binding("nonzero",consumer+(first?54n:11n));
    binding("cost",length);
    spec.push(source("sub32"));
  }
  return spec;
}

// One checked path through the PE32 precision-status helper. Match
// the constant load, double spill and return from the recorded PCs.
// The two windows have different live inputs at the caller.
function statusLayout({part,windows,head,via,site,consumer,chain}) {
  const prefix=via===undefined?0:23,call=via??head;
  if(chain || consumer!==call+7n)throw Error("Expected a precision status call");
  function opcode(pc,hex) {
    const base=pc&-4096n,bytes=fetchWindow(part,base),i=Number(pc-base);
    return part.map.get(base)?.immutable && bytes?.subarray(i,i+hex.length/2).toString("hex")===hex;
  }
  const store=part.pcs[windows[0].entry+prefix+16];
  if(!opcode(call,"6a20e8") || !opcode(store-2n,"d9ebdd1c249b") ||
      !opcode(consumer,"5983e6ef") || windows.some(({entry,lengths,before})=>{
        const i=entry+prefix;
        return lengths.length!==1 || lengths[0]!==prefix+30 ||
          part.pcs[entry]!==head || part.pcs[i]!==call || part.pcs[i+2]!==site ||
          part.pcs[i+15]!==store-2n || part.pcs[i+16]!==store || part.pcs[i+17]!==store+3n ||
          part.pcs[i+21]!==consumer || !opcode(part.pcs[i+29],"c3") ||
          (!prefix && before[5]!==before[4]+24n) ||
          (before[FCW]&0xf3fn)!==0x3fn || (before[FSW]&0xb8c0n)!==0n ||
          before[FTW]!==0xffffn || before.subarray(DATA_BASES,DATA_BASES+4).some(x=>x!==0n);
      }))throw Error("Unproved x87 precision status window");
  return ["(global $outer i32 (i32.const "+Number(!!prefix)+"))",
    "(global $storePC i64 (i64.const "+store+"))",
    "(global $ret i32 (i32.const "+consumer+"))"];
}

function projectionLayout(part,head) {
  const operand=(pc,prefix)=>operandAt(part,pc,prefix);
  const target=offset=>BigInt.asUintN(32,head+offset+5n+operand(head+offset,[0xe8]));
  const constants={
    distanceScale:operand(target(0xa7n)+0x20n,[0xdc,0x0d]),
    detScale:operand(target(0x23en)+0x34n,[0xd8,0x0d]),
    edgeLimit:operand(head+0x278n,[0xdc,0x1d]),
  };
  return ["(global $head i32 (i32.const "+head+"))",
    ...Object.entries(constants).map(([name,va])=>"(global $"+name+" i64 (i64.const "+va+"))")];
}

// Match two nested calls and both returns on every complete trip.
// Only input data, including the result of the box test, determines
// the executed branches in the timed control.
function boundsLayout({part,windows,nested,head:caller,consumer,site:target,via,chain}) {
  const single=consumer!==undefined;
  if (single && (via!==undefined || nested)) throw Error("Unexpected bounds entry");
  if (!single && !nested) throw Error("Missing nested bounds call");
  const {head,inner:fn,back,latch:site,atLatch=false}=nested??{head:chain?.middle??caller,inner:target,back:consumer};
  const pc=i=>part.pcs[i],start=atLatch?site:head;
  if (back!==head+0x72n) throw Error("Unexpected bounds return");
  for (const {entry,lengths,before} of windows) {
    if (chain) {
      const end=entry+lengths[0],ret=chain.returnPC;
      if(lengths.length!==1 || !vectorSteps.includes(lengths[0]-50) ||
          before.subarray(DATA_BASES,DATA_BASES+4).some(Boolean) ||
          pc(entry)!==caller || pc(entry)!==ret-29n || pc(entry+9)!==ret-5n ||
          pc(entry+10)!==head || pc(entry+45)!==back-5n || pc(entry+46)!==fn ||
          ![fn+0xdcn,fn+0x1aen].includes(pc(end-5)) ||
          pc(end-4)!==back || pc(end-3)!==back+3n ||
          pc(end-2)!==ret || pc(end-1)!==ret+2n)
        throw Error("Expected one nested bounds call through the outer result branch");
      continue;
    }
    if (single) {
      const end=entry+lengths[0];
      if (lengths.length!==1 || !vectorSteps.includes(lengths[0]-38) ||
          before.subarray(DATA_BASES,DATA_BASES+4).some(Boolean) ||
          pc(entry)!==head || pc(entry+35)!==back-5n || pc(entry+36)!==fn ||
          ![fn+0xdcn,fn+0x1aen].includes(pc(end-3)) ||
          pc(end-2)!==back || pc(end-1)!==back+3n)
        throw Error("Expected one bounds transform and return");
      continue;
    }
    let at=entry;
    for (const n of lengths) {
      const latch=atLatch?at:at+n-(pc(at+n-16)===site?16:18);
      const skip=pc(latch+2)===site+4n;
      const next=latch+(skip?16:18),call=atLatch?next:at;
      const depth=n-(skip?54:56),ret=call+36+depth;
      if (!vectorSteps.includes(depth) || pc(at)!==start ||
          pc(call)!==head || pc(call+35)!==back-5n || pc(call+36)!==fn ||
          ![fn+0xdcn,fn+0x1aen].includes(pc(ret-1)) ||
          pc(ret)!==back || pc(ret+1)!==back+3n || pc(ret+2)!==site ||
          pc(latch)!==site || pc(latch+2)!==site+(skip?4n:8n) ||
          pc(next-10)!==site-29n || pc(next-1)!==site-5n ||
          pc(next)!==head || pc(at+n)!==start)
        throw Error("Unexpected nested bounds traversal at instruction "+at);
      at+=n;
    }
  }
  return [
    ...(chain?["(global $site i32 (i32.const "+chain.returnPC+"))"]:single?[]:[
      "(global $entry i64 (i64.const "+start+"))",
      "(global $atLatch i32 (i32.const "+Number(atLatch)+"))",
      "(global $site i32 (i32.const "+site+"))",
    ]),
    "(global $back i32 (i32.const "+back+"))",
    "(global $callee i64 (i64.const "+fn+"))",
    "(global $halfAddress i64 (i64.const "+operandAt(part,fn+0x41n,[0xdd,0x05])+"))",
    "(global $midpoint i64 (i64.const "+operandAt(part,head+0x29n,[0xdd,0x05])+"))",
    source("sub32"),
  ];
}

// The two outer entries share the same call and result consumer. The
// initial function entry saves the caller's R8 as RSI. The update
// loop gets that argument from R13. Leave the existing direct controls
// byte-identical when only the inner block or update is requested.
function fieldSource(prologue,leaf=false) {
  const bits=specializeText(source("field-bits"),"field",{
    stack:leaf?'(i64.store (i64.const 32) (i64.add (local.get $sp) (i64.const 8)))':
      `  (i64.store (i64.const 32) (i64.sub (local.get $sp) (i64.const 40)))
  (i64.store (i64.const 40) (local.get $stream))
  (i64.store (i64.const 48) (local.get $obj))`,
    next:leaf?"(i64.load (local.get $s))":"(i64.add (i64.load (local.get $s)) (i64.const 4))",
  });
  if(leaf)return specializeText(source("field-leaf"),"field",{bits});
  const prefix=source(prologue?"field-entry":"field-update");
  return specializeText(source("field"),"field",{prefix,saved:prologue?"64":"104",bits});
}

// A complete narrow bit-field lookup through TEST/J(S). The table
// addresses come from the relocated RIP operands.
function fieldLayout({part,windows,head,site,via,consumer,leafOnly},spec) {
  const outer=via!==undefined,caller=via??head,prologue=outer && head===caller-0x140n;
  const relative=(pc,op)=>pc+BigInt(op.length+4)+BigInt.asIntN(32,operandAt(part,pc,op));
  if (leafOnly) {
    if(site!==head+0x180n || windows.some(({entry,lengths})=>
        lengths.length!==1 || part.pcs[entry]!==head ||
        part.pcs[entry+lengths[0]-1]!==site))
      throw Error("Expected an independent field lookup ending at RET");
    const masks=relative(head+9n,[0x4c,0x8d,0x05]);
    spec.push("(global $masks i64 (i64.const "+masks+"))");
    return fieldSource(false,true);
  }
  if (consumer!==caller+42n || (outer && !prologue && head!==caller-22n))
    throw Error("Unexpected field caller");
  for (const {entry,lengths,before} of windows) {
    const n=lengths[0],end=entry+n;
    const input=prologue?14:outer?(n>=125?92:63):0;
    const callee=entry+input+11;
    if (lengths.length!==1 || ![33,40].includes(n-input) ||
        part.pcs[entry]!==head || part.pcs[entry+input]!==caller ||
        part.pcs[callee-1]!==consumer-5n || part.pcs[callee]!==site ||
        part.pcs[end-3]!==site+0x180n || part.pcs[end-2]!==consumer ||
        part.pcs[end-1]!==consumer+2n ||
        (outer && part.pcs[callee-12]!==caller-0x10en) ||
        (prologue && part.pcs[entry+7]!==caller-0x125n) ||
        (outer && !prologue && (before[0]!==0n || before[15]!==2n || before[MXCSR]!==0x1fa0n ||
          part.pcs[entry+7]!==caller+0x49fn)))
      throw Error("Expected a complete field lookup and result branch");
  }
  const masks=relative(site+9n,[0x4c,0x8d,0x05]);
  const cookie=outer?relative(caller-0x125n,[0x48,0x8b,0x05]):0n;
  spec.push("(global $outer i32 (i32.const "+Number(outer)+"))",
    "(global $returnPC i64 (i64.const "+consumer+"))",
    "(global $callerPC i64 (i64.const "+(caller-0x109n)+"))",
    "(global $loopPC i64 (i64.const "+(caller+0x49fn)+"))",
    "(global $masks i64 (i64.const "+masks+"))","(global $cookie i64 (i64.const "+cookie+"))");
  return fieldSource(prologue);
}

function compute(context,name,layout,file,exposure) {
  const {module,part,wide,mode,head,site,windows,save}=context;
  const sweep=name==="sweep",bounds=name==="bounds";
  const consumer=context.consumer!==undefined;
  if (name==="fpstatus" && context.via===undefined)
    layout={...layout,lengths:[30],writes:{stackRange:48}};
  if (name==="field" && context.leafOnly)layout={...layout,lengths:[20,27]};
  if (name==="object-call" && context.alternate!==undefined)
    layout={...layout,lengths:[25,26,27,28]};
  const atCallee=sweep && !!context.caller?.atCallee;
  const atCall=sweep && !atCallee && (!!context.caller || (consumer && context.via===undefined));
  const callee=atCallee?head:site;
  // A standalone caller includes both result instructions. A rotated
  // input already paid for those at the opposite edge of the window.
  if (consumer && (bounds || atCall)) {
    layout={...layout,lengths:vectorSteps.map(n=>n+(context.chain?50:bounds?38:7))};
  }
  if (layout.wide!==wide || !windows.every(w=>w.lengths.every((n,i)=>
      !consumer && (atCall || atCallee) && !i ? vectorSteps.includes(n-(atCall?5:0)) : layout.lengths.includes(n))))
    throw Error("Unexpected architecture or cycle length for "+name);
  const data=directMemory(module,part,wide,mode);
  const {env,pages,maximum,frame}=data;
  if (name==="field" && context.via===undefined)
    layout={...layout,writes:context.leafOnly?{stack:16}:{stack:80,sample:4}};
  const proof=addressProof(part,pages,layout);
  const face=name==="triangle",vector=name==="vector",shifted=sweep && consumer;
  const spec=[];
  const body=name==="object-call"?objectBody(context.alternate!==undefined):
    name==="field"?fieldLayout(context,spec):face?projectedFace():
    exposure?publication(source(name),exposure.flags,exposure.late):source(name,consumer,atCall,!!context.chain);
  if (name==="object-call" || name==="tls-call") spec.push(...indirectLayout(context,name==="tls-call"));
  if (name==="fpstatus") spec.push(...statusLayout(context));
  if (face) spec.push(...projectionLayout(part,head));
  if (name==="overlap") {
    const {consumer}=context;
    if (consumer!==head+18n || context.via!==undefined ||
        windows.some(({entry,lengths,before})=>lengths.length!==1 ||
          part.pcs[entry]!==head || part.pcs[entry+5]!==site ||
          part.pcs[entry+lengths[0]-2]!==consumer ||
          part.pcs[entry+lengths[0]-1]!==consumer+2n ||
          (before[FCW]&0xf3fn)!==0x3fn || (before[FSW]&0x38a0n)!==32n ||
          before[FTW]!==0xffffn || before.subarray(DATA_BASES,DATA_BASES+4).some(Boolean)))
      throw Error("Expected a flat 24-bit x87 box call through the result branch");
    spec.push("(global $callee i64 (i64.const "+site+"))","(global $consumer i32 (i32.const "+consumer+"))");
  }
  if (name==="plane" || face || vector || sweep || bounds) {
    for (const {before,entry} of windows) {
      if ((before[FCW]&0xf3fn)!==0x3fn || (before[FSW]&0x38a0n)!==32n ||
          before[FTW]!==0xffffn || (!vector && !sweep && !bounds && part.pcs[entry+13]!==head+21n))
        throw Error("Expected masked, nearest 24-bit x87, empty stack and sticky precision");
    }
    if (bounds) spec.push(...boundsLayout(context));
    else if (vector || sweep) {
      const fn=sweep?callee:head;
      const exits=[fn+0xdcn,fn+0x1aen];
      if (sweep) {
        const pc=context.consumer ?? context.caller?.afterReturn ?? head;
        for (const {entry,lengths,before} of windows) {
          if (shifted) {
            const miss=head===pc+4n,setup=atCall?7:miss?17:16,end=entry+lengths[0];
            const block=atCall?head:context.via;
            // The input is already past TEST and JNZ. Require the actual
            // incoming edge and one complete CALL, RET and consumer.
            if (lengths.length!==1 || context.caller || block!==pc-14n ||
                (!atCall && !miss && head!==pc-0x35n) ||
                before.subarray(DATA_BASES,DATA_BASES+4).some(Boolean) ||
                part.pcs[entry]!==head || part.pcs[entry+setup-7]!==block ||
                part.pcs[entry+setup-3]!==pc-5n || part.pcs[entry+setup-2]!==callee ||
                !exits.includes(part.pcs[end-3]) || part.pcs[end-2]!==pc ||
                part.pcs[end-1]!==pc+2n || !vectorSteps.includes(lengths[0]-setup))
              throw Error("Expected one traversal through the result branch");
            continue;
          }
          let at=entry;
          for (const n of lengths) {
            const first=(atCall || atCallee) && at===entry;
            const setup=first?(atCallee?0:5):part.pcs[at+2]===pc+4n?17:16;
            if (part.pcs[at] !== (first?head:pc) || (setup===16 && part.pcs[at+2]!==pc-0x35n) ||
                part.pcs[at+setup-1]!==pc-5n ||
                part.pcs[at+setup]!==callee || !exits.includes(part.pcs[at+n-1]) ||
                !vectorSteps.includes(n-setup))
              throw Error("Expected one traversal through the box test");
            at+=n;
          }
        }
        spec.push("(global $head i32 (i32.const "+pc+"))",
          "(global $callee i64 (i64.const "+callee+"))","(global $atCallee i32 (i32.const "+Number(atCallee)+"))",
          "(global $atCall i32 (i32.const "+Number(atCall)+"))",
          "(global $firstPC i64 (i64.const "+head+"))");
      } else if (!exits.includes(site) || !windows.every(w=>w.lengths.length===1 &&
          exits.includes(part.pcs[w.entry+w.lengths[0]-1])))
        throw Error("Expected one vector call and return");
      const address=operandAt(part,fn+0x41n,[0xdd,0x05]);
      spec.push("(global $halfAddress i64 (i64.const "+address+"))");
    } else spec.push("(global $site i32 (i32.const "+site+"))",
      "(global $return i32 (i32.const "+(head+21n)+"))",source("sub32"));
  }
  if (name==="fill") {
    // A complete back edge still has at least one byte left. The
    // terminating iteration and all partial prefixes are checked in
    // the CPU tests. The control needs only a forward, flat PE32 fill.
    const base=head&-4096n,code=fetchWindow(part,base),i=Number(head-base);
    if(site!==head || code?.[i]!==0xf3 || code[i+1]!==0xaa)
      throw Error("Expected a recorded REP STOSB");
    for(const {before,budget} of windows) {
      if((readFlags(before)&0x400n) || before[DATA_BASES] || (before[1]&0xffffffffn)<=budget)
        throw Error("Expected a forward PE32 fill prefix with flat ES");
    }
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
    const arithmetic=(face?["mul","sum","div"]:["mul","sum"]).map(op=>imported ?
      '(import "verify" "'+op+'" (func $'+op+' (param f32 f32) (result f32)))':
      '(func $'+op+' (param f32 f32) (result f32) (f32.'+(op==="sum"?"add":op)+' (local.get 0) (local.get 1)))');
    const text=['(module (import "env" "memory" (memory i64 1 '+maximum+' shared))',
      ...addresses,...arithmetic,...spec,body,')'].join("\n");
    if(!imported)context.saveCalculation?.(text);
    return assemble(text);
  }
  const verify={...proof.imports,mul:checked((a,b)=>a*b),sum:checked((a,b)=>a+b),div:checked((a,b)=>a/b)};
  const validator=new WebAssembly.Instance(new WebAssembly.Module(make(true)),{env,verify}).exports.f;
  for (const w of windows) {
    if (face || sweep || bounds) {
      // An equal total need not have taken the same branches in order.
      data.reset(w);
      let retired=0n;
      for (const length of w.lengths) {
        const n=BigInt(length);
        const done=validator(0n,0n,0n,0n,n);
        if (done!==n) throw Error("Unexpected "+name+" path length");
        retired+=done;
        if (sweep) {
          const next=shifted?context.consumer+(frame[0]?-0x35n:4n):(context.caller?.afterReturn ?? head);
          if (frame[PC]!==next) throw Error("Unexpected box return address");
          const ret=part.pcs[w.entry+Number(retired)-(shifted?3:1)];
          if (frame[0]!==BigInt(ret===callee+0x1aen))
            throw Error("Unexpected box test result at "+ret.toString(16));
        }
      }
      sameState({retired,frame,pages},w.expected,name+" single trips @"+w.entry);
      if (w.lengths.length===1 && retired===w.budget) continue;
    }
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
  if (file && !["plane","scan","stereo"].includes(name)) throw Error("No native control for "+name);
  return context=>{
    const rows=[compute(context,name,calculations[name],file)];
    if (exposure && name==="plane") for (const option of [
      {label:"eachFlags",flags:true},{label:"lateX87",late:true},{label:"eachFlagsLateX87",flags:true,late:true},
    ]) rows.push(compute(context,name,calculations[name],undefined,option));
    return rows;
  };
}
