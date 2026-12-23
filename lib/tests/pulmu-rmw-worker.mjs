// SPDX-License-Identifier: MIT
// Both workers run the same translated LOCK XADD with distinct register
// files and shared memory. A pair-lock conflict can always retry at RIP.
import { parentPort, workerData } from "node:worker_threads";
const {module,memory,regsPtr,cpu,codePtr,pc,epoch,stripes,pair,seen,start} = workerData;
const {f} = new WebAssembly.Instance(module,{env:{memory}}).exports;
const regs = new BigUint64Array(memory.buffer,Number(regsPtr),18);
parentPort.postMessage("ready");
Atomics.wait(start,0,0);
for (let i=0;i<seen.length/2;) {
  regs[16] = pc;
  regs[2] = 1n;
  const n = f(regsPtr,cpu,codePtr,1n,epoch,stripes,pair);
  if (!n) continue;
  if (n !== 1n || Atomics.add(seen,Number(regs[2]),1) !== 0) throw Error("Duplicate XADD result");
  ++i;
}
