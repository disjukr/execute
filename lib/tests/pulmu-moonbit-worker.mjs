// SPDX-License-Identifier: MIT
import { parentPort, workerData } from "node:worker_threads";

const { module, memory, frame, iterations, variable, base, offset, lock, ready } = workerData;
const state = new BigUint64Array(memory.buffer, Number(frame), 61);
state[1] = iterations;
state[3] = base + variable;
state[16] = 0x140001000n;
state[60] = lock;
const f = new WebAssembly.Instance(module, { env: { memory } }).exports.f;
const gate = new Int32Array(memory.buffer, ready, 1);
parentPort.postMessage("ready");
Atomics.wait(gate, 0, 0);
const retired = f(frame, base, offset, 8192n, 5n * iterations);
parentPort.postMessage([retired, state[2], state[58]]);
