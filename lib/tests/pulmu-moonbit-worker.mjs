// SPDX-License-Identifier: MIT
import { parentPort, workerData } from "node:worker_threads";

import { FRAME_BYTES, LOCK, STOP } from "../../pulmu/runtime/flat.mjs";
import { PagedCpu, PageSpace } from "../../pulmu/runtime/paged.mjs";

const { module, memory, frame, iterations, variable, base, offset, lock, ready } = workerData;
const state = new BigUint64Array(memory.buffer, Number(frame), FRAME_BYTES / 8);
state[1] = iterations;
state[3] = base + variable;
state[16] = 0x140001000n;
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
  const cpu = new PagedCpu(compiler, { frame, lock, lockMask: workerData.lockMask,
    versionedLocks: workerData.versionedLocks, space, maximum: 1n, tier, warmup: 96,
    deopt: tier === 1, follow: tier === 1 ? "observed" : true });
  execute = n => cpu.run(n);
} else {
  const f = new WebAssembly.Instance(module, { env: { memory } }).exports.f;
  execute = n => f(frame, base, offset, 8192n, n);
}
const gate = new Int32Array(memory.buffer, ready, 1);
parentPort.postMessage("ready");
Atomics.wait(gate, 0, 0);
const retired = execute((workerData.perIteration ?? 5n) * iterations);
parentPort.postMessage([retired, state[2], state[STOP]]);
