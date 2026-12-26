// SPDX-License-Identifier: MIT
// Revisit pages after a CPU yields. Keep worker start-up, module
// compilation, allocation and the initial warm-up out of timed samples.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { isMainThread, parentPort, Worker, workerData } from "node:worker_threads";
import { bindEngine, keepPage } from "../pulmu/runtime/js/engine.mjs";

const control=4096n, table=8192n;
const widths=[8,16,32,64,128,256];
function pageInputs(pages) {
  // Mix register tapes, generic handlers and operand counts. The
  // repeated XCHG and INC instructions have no memory side effects.
  return Array.from({length:pages},(_,p)=>{
    const code=Buffer.alloc(4096,0xcc);
    const starts=[];
    let at=0;
    for (let i=0;at<=4096-256;++i) {
      const size=widths[(i+p)%widths.length];
      const n=(size-4)>>2;
      const inc=(i&1)?"ffc2":"ffc6";
      const xchg=(i&2)?"87c1":"87d8";
      code.write((inc+xchg).repeat(n),at,"hex");
      starts.push([BigInt(at),BigInt(2*n+1)]);
      at+=size;
    }
    return {code,starts,base:0x440000n+BigInt(p*4096)};
  });
}

const keys=["lookups","hits","published","busy","evictions","predicted","bytes"];
function measure(cpu,frame,memory,pages,iterations) {
  const f=new BigUint64Array(memory.buffer,Number(frame),128);
  const read=()=>keys.map((_,i)=>Number(cpu.decodeMetric(i)));
  const before=read();
  let blocks=0,retired=0n;
  const start=performance.now();
  for (let i=0;i<iterations;++i) for (const {code,base,starts} of pages) {
    keepPage(cpu,code,base,1n,false);
    for (const [offset,budget] of starts) {
      f[16]=base+offset;
      const n=cpu.f(frame,base,1n,0n,budget);
      if (n!==budget || f[124]!==11n || f[16]!==base+offset+(n-1n)*2n+1n)
        throw Error("Incorrect exit in decoded block");
      ++blocks;
      retired+=n;
    }
    cpu.dropPage(base);
  }
  const wallMs=performance.now()-start;
  return [blocks,Number(retired),wallMs,...read().map((n,i)=>n-before[i])];
}

// Each sample uses the same amount of work per worker. Trace counters
// are only enabled on a separate replay after timing has stopped.
async function sample(module, cpus, pages, sets) {
  const size=1n+BigInt(sets*3/16);
  const memory=new WebAssembly.Memory({initial:size, maximum:size, address:"i64", shared:true});
  const word=new BigUint64Array(memory.buffer,Number(control),1);
  const sync=new Int32Array(memory.buffer,Number(control)+8,3);
  if (sets) Atomics.store(word,0,table | BigInt(sets-1));
  const workers=[];
  function task(id) {
    const worker=new Worker(new URL(import.meta.url),{
      workerData:{module,memory,id,pages},
    });
    workers.push(worker);
    return new Promise((resolve,reject)=>{
      let result;
      worker.on("message",message=>{
        if (message==="ready" || message==="timed") {
          const phase=message==="ready" ? 1 : 2;
          if (Atomics.add(sync,phase,1)+1===cpus) {
            Atomics.store(sync,0,phase);
            Atomics.notify(sync,0);
          }
        } else result=message;
      });
      worker.on("error",reject);
      worker.on("exit",code=>!code && result ? resolve(result) : reject(Error("decode worker exited "+code)));
    });
  }
  try {
    const rows=await Promise.all(Array.from({length:cpus},(_,i)=>task(i)));
    const [blocks,retired]=rows[0].timed;
    const wallMs=Math.max(...rows.map(x=>x.timed[2]));
    for (const {timed,observed} of rows) {
      assert.equal(timed[0],blocks);
      assert.equal(timed[1],retired);
      assert.equal(timed[3],0);
      assert.equal(observed[3],sets ? observed[0] : 0);
    }
    const totals=Object.fromEntries(keys.map((k,i)=>[k,rows.reduce((n,x)=>n+x.observed[3+i],0)]));
    return {cpus,pages,sets,cacheBytes:sets*12288,blocks:cpus*blocks,retired:cpus*retired,
      nsPerBlock:1e6*wallMs/(cpus*blocks),...totals};
  } finally {
    await Promise.all(workers.map(w=>w.terminate()));
  }
}

if (!isMainThread) {
  const {module,memory,id,pages}=workerData;
  const frame=BigInt(id*1024);
  const sync=new Int32Array(memory.buffer,Number(control)+8,3);
  const cpu=bindEngine(module,{memory,page:()=>-1n},{frame,shared:2});
  cpu.useDecodeCache(control);
  const inputs=pageInputs(pages);
  measure(cpu,frame,memory,inputs,Math.max(2,128/pages));
  parentPort.postMessage("ready");
  Atomics.wait(sync,0,0);
  const timed=measure(cpu,frame,memory,inputs,512/pages);
  parentPort.postMessage("timed");
  Atomics.wait(sync,0,1);
  cpu.configure(1,0,-1);
  const observed=measure(cpu,frame,memory,inputs,2);
  parentPort.postMessage({timed,observed});
} else {
  const root=process.argv[2], repeat=Number(process.argv[3] ?? 5);
  if (!root || !Number.isSafeInteger(repeat) || repeat<1)
    throw Error("Pass a --pulmu-cpu build directory and optionally a repetition count");
  const host=new WebAssembly.Module(readFileSync(join(root,"assets","process.wasm")));
  const [compiler]=WebAssembly.Module.customSections(host,"execute.pulmu");
  const [engine]=WebAssembly.Module.customSections(new WebAssembly.Module(compiler),"pulmu.execution");
  const module=new WebAssembly.Module(engine);
  const matrix=[0,128,1024];
  for (const cpus of [1,4]) for (const pages of [16,128]) for (let i=0;i<repeat;++i) {
    for (const sets of (i%2 ? matrix.toReversed() : matrix)) {
      const row=await sample(module,cpus,pages,sets);
      console.log(JSON.stringify({iteration:i,...row}));
    }
  }
}
