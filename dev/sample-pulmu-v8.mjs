// SPDX-License-Identifier: MIT
// Only profile modules rebuilt and validated on this immutable recording.
// A name section disambiguates similarly sized functions in the same V8
// process. It changes no instructions, imports or exports.
import {setFlagsFromString} from "node:v8";
import {createHash} from "node:crypto";
import {assemble,directMemory,cycleBinder} from "../pulmu/bench/cycle.mjs";
import {pulmuCallPolicies} from "../pulmu/tier3/specialize/function-options.mjs";
import {PC} from "../pulmu/runtime/js/flat.mjs";
import {sameState} from "../pulmu/bench/replay.mjs";
import {countBody} from "./pulmu-cycle-ops.mjs";

export function nameEntry(bytes,label,role,binding) {
  let i=8,defined=0;
  function leb(n) {
    const encoded=[];
    while (n>=128) {
      encoded.push((n&127)|128);
      n>>>=7;
    }
    return [...encoded,n];
  }
  function word() {
    let n=0;
    for (let shift=0;shift<35 && i<bytes.length;shift+=7) {
      const b=bytes[i++];
      n+=(b&127)*2**shift;
      if (b<128) return n;
    }
    throw Error("Invalid section length");
  }
  while (i<bytes.length) {
    const id=bytes[i++];
    const length=word(),end=i+length;
    if (end>bytes.length) throw Error("Truncated Wasm section");
    if (id===3) defined=word();
    if (id===7) {
      let index;
      const count=word();
      for (let k=0;k<count;++k) {
        const length=word();
        const f=length===1 && bytes[i]===102;
        i+=length;
        if (i>=end) throw Error("Truncated Wasm export");
        const kind=bytes[i++],id=word();
        if (f && kind===0) index=id;
      }
      if (index===undefined) throw Error("Expected a function export f");
      if (i!==end || !/^[a-zA-Z0-9_]{1,64}$/.test(label))
        throw Error("Invalid benchmark function");
      const module=new WebAssembly.Module(bytes);
      const first=WebAssembly.Module.imports(module).filter(e=>e.kind==="function").length;
      if (role) {
        // Each actual CALL owns a caller/consumer pair right before
        // the wrapper. Version 3 aliases all enter the same pair.
        const receipt=WebAssembly.Module.customSections(module,"pulmu:calls");
        const [version,mode,sites,counters]=new Uint8Array(receipt[0]);
        const aliases=version===3 && sites>=2 && sites<=4;
        const chain=version===4 && sites===2 && [1,3,5].includes(mode) && binding===undefined;
        // Indirect calls have one sender/consumer pair. Their three
        // signed labels (four for the second target) follow the header.
        const indirect=version===5 || version===6;
        const size=version===6 ? 36 : indirect ? 28 : 4;
        const predicted=sites===1 && (version===5 ?
          ["dispatch","call","return","values","live","adaptive"].includes(pulmuCallPolicies[mode-1]) :
          version===6 && pulmuCallPolicies[mode-1]==="return");
        const single=aliases || predicted || (version===2 && sites===1);
        const pairs=version===1 || chain ? sites : single ? 1 : 0;
        const outer=role==="outer" || role==="tail";
        const slot=chain?(outer?1:0):binding??(pairs===1?0:undefined);
        if (receipt.length!==1 || receipt[0].byteLength!==size || !pairs || pairs>4 || !mode || mode>pulmuCallPolicies.length ||
            !Number.isInteger(slot) || slot<0 || slot>=pairs ||
            counters!==0 || defined<2*pairs+2 || index!==first+defined-1 ||
            !(chain && outer) && !["callee","caller","consumer","wrapper"].includes(role))
          throw Error("Expected one uninstrumented caller binding");
        if (role==="callee") index=first;
        if (role==="caller" || role==="outer") index-=2*(pairs-slot);
        if (role==="consumer" || role==="tail") index-=2*(pairs-slot)-1;
      }
      if (index<first || index>=first+defined) throw Error("Expected a local benchmark function");
      const names=leb(defined);
      for (let j=first;j<first+defined;j++) {
        const name=j===index?label:label+"_aux"+j;
        names.push(...leb(j),...leb(name.length),...Buffer.from(name));
      }
      const section=[4,...Buffer.from("name"),1,...leb(names.length),...names];
      return {index,ordinal:index-first,wasm:Buffer.concat([bytes,Buffer.from([0,...leb(section.length),...section])])};
    }
    i=end;
  }
  throw Error("Missing benchmark function");
}

// The JS replayer spends more time restoring and checking snapshots
// than running some kernels. For PC sampling only, batch 128 identical
// executions behind a Wasm call, resetting every changed byte each time.
// The upper half of the metadata page is private to the replay driver.
// Check retirement on every call and the entire frame and heap both
// on the first call and after each batch. Never use this loop for timing.
function burst(data,w,base) {
  const {env,epoch,maximum,frame,pages}=data;
  let next=32768;
  const copies=[];
  function copy(offset,bytes) {
    const from=next;
    next+=bytes.length;
    if (next>65536) throw Error("V8 profiling snapshot exceeds private scratch space");
    copies.push({offset,bytes,from});
  }
  copy(0,new Uint8Array(w.before.buffer,w.before.byteOffset,w.before.byteLength));
  for (const [i,{initial}] of w.pages.entries()) {
    const expected=w.expected.pages[i];
    if (initial.equals(expected)) continue;
    const first=initial.findIndex((v,k)=>v!==expected[k]);
    const last=initial.findLastIndex((v,k)=>v!==expected[k]);
    copy(pages[i].byteOffset+first,initial.subarray(first,last+1));
  }
  const moves=copies.map(({offset,bytes,from})=>
    "(memory.copy (i64.const "+offset+") (i64.const "+from+") (i64.const "+bytes.length+"))");
  const code=assemble(`(module
    (import "env" "memory" (memory i64 1 ${maximum} shared))
    (import "env" "f" (func $f (param i64 i64 i64 i64 i64) (result i64)))
    (func (export "run") (param $n i32) (result i64) (local $used i64)
      (loop $again
        ${moves.join("\n")}
        (local.set $used (call $f (i64.const 0) (i64.const ${base}) (i64.const ${epoch})
          (i64.const 0) (i64.const ${w.budget})))
        (if (i64.ne (local.get $used) (i64.const ${w.budget})) (then unreachable))
        (br_if $again (local.tee $n (i32.sub (local.get $n) (i32.const 1)))))
      (local.get $used)))`);
  const driver=new WebAssembly.Module(code);
  return f=>{
    const {run}=new WebAssembly.Instance(driver,{env:{memory:env.memory,f}}).exports;
    return n=>{
      data.reset(w);
      for (const {from,bytes} of copies)
        new Uint8Array(env.memory.buffer,from,bytes.length).set(bytes);
      const retired=run(n);
      sameState({retired,frame,pages},w.expected,"V8 sample @"+w.entry);
    };
  };
}

// Follow the same public dispatcher as the timed call interval. A
// private function is never invoked by the driver with invented inputs.
function bindCalls({engine,epoch,maximum,env},instance,{pcs,origin}) {
  const entry=instance.exports.f;
  for (const pc of pcs) {
    engine.linkPage(pc&-4096n,epoch,entry,false,false);
    engine.markRegion(pc&-4096n,pc,entry,origin,0,false);
  }
  const driver=assemble(`(module
    (import "env" "memory" (memory i64 1 ${maximum} shared))
    (import "env" "run" (func $run (param i64 i64 i64 i64) (result i64)))
    (func (export "f") (param i64 i64 i64 i64 i64) (result i64)
      (call $run (local.get 0) (local.get 4) (local.get 2) (i64.load offset=${8*PC} (local.get 0)))))`);
  return new WebAssembly.Instance(new WebAssembly.Module(driver),
    {env:{memory:env.memory,run:engine.runChain}}).exports.f;
}

export function sampleV8(context,artifacts,names,ms) {
  if (!process.execArgv.includes("--prof") || process.arch!=="x64" ||
      !Number.isInteger(ms) || ms<50 || ms>60000 || new Set(names).size!==names.length)
    throw Error("Use the x64 V8 profiling driver with distinct functions and a 50..60000 ms duration");
  const {module,part,wide,mode,windows,head,plan,other,save}=context;
  const {callGroup}=context;
  const selected=names.flatMap(name=>{
    if (callGroup && name===context.control) return [{name,bytes:artifacts.get(name),control:true}];
    if (callGroup) {
      const match=/^(group[A-Z][A-Za-z0-9]*)(?:_(caller|callee|consumer|outer|tail))?$/.exec(name);
      if (!match || !artifacts.has(match[1]))
        throw Error("Expected a direct group with an optional caller, callee, consumer, outer or tail role");
      const bytes=artifacts.get(match[1]);
      if (name!==match[1] && bytes) save({[name]:bytes});
      return [{name,bytes,role:match[2]??"wrapper"}];
    }
    const source=name.startsWith("candidate")?other:plan;
    const id=source?.variants.find(v=>name===v.name ||
      name==="candidate"+v.name[0].toUpperCase()+v.name.slice(1));
    if (!id) return [{name,bytes:artifacts.get(name)}];
    // Profile each public entry with its actual partners. Keep all
    // other functions unnamed so their samples cannot be attributed
    // to the active entry. Tier 3's precise continuation remains Tier 1.
    const bindings=id.name==="tier1"?id.bindings:id.bindings.slice(0,1);
    return bindings.map(({wasm:bytes},i)=>{
      const key=i?name+"_"+(i+1):name;
      if (!artifacts.has(key)) save({[key]:bytes});
      return {name:key,bytes,id,indexInPair:i};
    });
  });
  if (new Set(selected.map(t=>t.name)).size!==selected.length) throw Error("Duplicate V8 target");
  return selected.map(({name,bytes,id,indexInPair,role,control})=>{
    const active=control?{...context,callGroup:undefined}:context;
    const links=name.startsWith("groupShared") && callGroup?.sharedPcs ?
      {...callGroup,pcs:callGroup.sharedPcs} : callGroup;
    const bind=(data,instance)=>active.callGroup ? bindCalls(data,instance,links) : id?cycleBinder(data,id)((b,i)=>i===indexInPair?
      instance.exports:new WebAssembly.Instance(b.module,{env:data.env}).exports).f:instance.exports.f;
    if (!bytes) throw Error("Unknown cycle function "+name);
    const label="pulmuCycle_"+name;
    const binding=name.startsWith("groupShared")?callGroup?.sharedBinding:undefined;
    const {index,ordinal,wasm}=nameEntry(bytes,label,role,binding);
    const operations=countBody(active,bytes,bind,role?ordinal:undefined);
    const data=directMemory(module,part,wide,mode,undefined,{dispatch:!!active.callGroup});
    const {env}=data;
    const drivers=windows.map(w=>burst(data,w,head&-4096n));
    setFlagsFromString("--print-wasm-code-function-index="+index);
    try {
      const f=bind(data,new WebAssembly.Instance(new WebAssembly.Module(wasm),{env}));
      const invoke=drivers.map(init=>init(f));
      let done=0;
      const run=()=>{
        for (const execute of invoke) execute(1);
        const end=performance.now()+ms;
        do {
          for (const execute of invoke) execute(128);
          done+=128;
        } while (performance.now()<end);
      };
      if (data.scope) data.scope(run);
      else run();
      return {label,index,done,operations,sha256:createHash("sha256").update(bytes).digest("hex")};
    } finally {
      setFlagsFromString("--print-wasm-code-function-index=-1");
    }
  });
}
