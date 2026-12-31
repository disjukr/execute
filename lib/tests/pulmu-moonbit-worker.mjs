// SPDX-License-Identifier: MIT
import { parentPort, workerData } from "node:worker_threads";

import { FRAME_BYTES, LOCK, STOP } from "../../pulmu/runtime/js/flat.mjs";
import { PagedCpu, PageSpace } from "../../pulmu/runtime/js/paged.mjs";

const { module, memory, frame, iterations, variable, base, offset, lock, ready } = workerData;
const state = new BigUint64Array(memory.buffer, Number(frame), FRAME_BYTES / 8);
state[1] = iterations;
state[3] = base + variable;
const { longMode = true, tickets } = workerData;
state[16] = longMode ? 0x140001000n : 0x401000n;
state[LOCK] = lock;
const { compiler, tier } = workerData;
let execute;
if (compiler) {
  const space = new PageSpace(compiler, memory);
  if (workerData.tagOffset) space.tagOffset = workerData.tagOffset;
  space.map(state[16], 16384n, 5);
  state[16] += workerData.entryOffset ?? 0n;
  space.map(base, offset, 3);
  space.map(base + 4096n, workerData.second ?? offset + 4096n, 3);
  if (tickets !== undefined) {
    state[7] = 0x600000n;
    space.map(state[7], tickets, 3);
  }
  const cpu = new PagedCpu(compiler, { frame, lock, longMode, lockMask: workerData.lockMask,
    versionedLocks: workerData.versionedLocks, space, maximum: 1n, tier, warmup: 96,
    trace: tickets !== undefined, deopt: tier === 1, follow: tier === 1 ? "observed" : true });
  execute = n => {
    if (tickets === undefined) return cpu.run(n);
    const slices = [1n,2n,5n,13n,37n,89n];
    let left = n;
    for (let i = tier; left; ++i) {
      const part = slices[i % slices.length];
      const budget = part < left ? part : left;
      const done = cpu.run(budget);
      if (done <= 0n || done > budget || state[STOP]) throw Error("LOCK XADD made no progress");
      left -= done;
    }
    if (tier > 0 && !cpu.counters().retired) throw Error("LOCK XADD loop was never compiled");
    return n;
  };
} else {
  const f = new WebAssembly.Instance(module, { env: { memory } }).exports.f;
  execute = n => f(frame, base, offset, 8192n, n);
}
const gate = new Int32Array(memory.buffer, ready, 1);
parentPort.postMessage("ready");
Atomics.wait(gate, 0, 0);
const retired = execute((workerData.perIteration ?? 5n) * iterations);
// The reader may be suspended inside a synchronous Wasm import.
if (workerData.acknowledge) {
  const ack = new Int32Array(memory.buffer, ready + 4, 1);
  Atomics.store(ack, 0, 1);
  Atomics.notify(ack, 0);
}
parentPort.postMessage([retired, state[2], state[STOP]]);
