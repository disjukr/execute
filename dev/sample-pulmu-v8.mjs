// SPDX-License-Identifier: MIT
// Only profile modules rebuilt and validated on this immutable recording.
// A name section disambiguates similarly sized functions in the same V8
// process. It changes no instructions, imports or exports.
import {setFlagsFromString} from "node:v8";
import {createHash} from "node:crypto";
import {assemble,directMemory} from "../pulmu/bench/cycle.mjs";
import {sameState} from "../pulmu/bench/replay.mjs";

export function nameEntry(bytes,label) {
  let i=8;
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
    if (id===7) {
      if (word()!==1 || word()!==1 || bytes[i++]!==102 || bytes[i++]!==0)
        throw Error("Expected only a function export f");
      const index=word();
      if (i!==end || index>=128 || !/^[a-zA-Z0-9_]{1,64}$/.test(label))
        throw Error("Invalid benchmark function");
      const names=[1,index,label.length,...Buffer.from(label)];
      const section=[4,...Buffer.from("name"),1,names.length,...names];
      return {index,wasm:Buffer.concat([bytes,Buffer.from([0,section.length,...section])])};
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

export function sampleV8(context,artifacts,names,ms) {
  if (!process.execArgv.includes("--prof") || process.arch!=="x64" ||
      !Number.isInteger(ms) || ms<50 || ms>60000 || new Set(names).size!==names.length)
    throw Error("Use the x64 V8 profiling driver with distinct functions and a 50..60000 ms duration");
  const {module,part,wide,mode,windows,head}=context;
  return names.map(name=>{
    const bytes=artifacts.get(name);
    if (!bytes) throw Error("Unknown cycle function "+name);
    const label="pulmuCycle_"+name;
    const {index,wasm}=nameEntry(bytes,label);
    const data=directMemory(module,part,wide,mode);
    const {env}=data;
    const drivers=windows.map(w=>burst(data,w,head&-4096n));
    setFlagsFromString("--print-wasm-code-function-index="+index);
    try {
      const f=new WebAssembly.Instance(new WebAssembly.Module(wasm),{env}).exports.f;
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
      return {label,index,done,sha256:createHash("sha256").update(bytes).digest("hex")};
    } finally {
      setFlagsFromString("--print-wasm-code-function-index=-1");
    }
  });
}
