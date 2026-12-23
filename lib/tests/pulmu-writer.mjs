// SPDX-License-Identifier: MIT
// Run the real aligned-store translation with private registers and a
// read-only view of the oracle's primed CPU translation caches.
import { parentPort, workerData } from "node:worker_threads";
const { module, memory, regsPtr, ymmOffset, cpu, codePtr, pc, epoch, stripes, pair, stop } = workerData;
const { f } = new WebAssembly.Instance(module,{env:{memory}}).exports;
const regs = new BigUint64Array(memory.buffer,Number(regsPtr),18);
const xmm = new BigUint64Array(memory.buffer,Number(regsPtr)+ymmOffset,2);
const mask = 0xffffffffffffffffn;
let n = 0n;
do {
  ++n;
  regs[16] = pc;
  xmm[0] = n;
  xmm[1] = n ^ mask;
  if (f(regsPtr,cpu,codePtr,1n,epoch,stripes,pair) !== 1n) throw Error("Aligned store did not retire");
  if (n === 1n) parentPort.postMessage("ready");
} while (!Atomics.load(stop,0));
