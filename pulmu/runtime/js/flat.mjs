// SPDX-License-Identifier: MIT
import { Compiler } from "./compiler.mjs";

export const ABI = 5;
export const PC = 16, CF = 17, REST = 23, XMM = 26;
export const MXCSR = 58, FCW = 59, FSW = 60, FTW = 61, SEGMENTS = 62;
export const FIP = 68, FDP = 69, FOP = 70, CODE_SELECTORS = 71, ST = 72, YMM_HIGH = 88;
export const DATA_BASES = 120, STOP = 124, FAULT = 125, LOCK = 126, LOCK_MASK = 127;
export const FRAME_BYTES = 8 * (LOCK_MASK + 1);
const bits = [0n, 2n, 4n, 6n, 7n, 11n];

export function readFlags(frame) {
  let result = frame[REST];
  for (let i = 0; i < bits.length; i++) result |= frame[CF + i] << bits[i];
  return result;
}

export function writeFlags(frame, flags) {
  frame[REST] = flags & ~0x8d5n;
  for (let i = 0; i < bits.length; i++) frame[CF + i] = (flags >> bits[i]) & 1n;
}

// Execute code from a sealed image against one contiguous guest mapping.
// Owners can provide a frame and mapping in an existing shared Memory64.
export class FlatCpu {
  #compiler;
  #entries = new Set();
  #run;
  #args;
  #maximum;
  #options;

  constructor(module, { memory, maximum, frame = 0n, offset, base, size, lock = null, ...options }) {
    const limit = BigInt(memory.buffer.byteLength);
    const end = frame + BigInt(FRAME_BYTES);
    if (frame < 0n || frame % 8n || end > limit || offset < 0n || size < 0n ||
        offset + size > limit || base < 0n || base + size > (1n << 64n) ||
        (size && frame < offset + size && end > offset))
      throw new RangeError("Invalid Pulmu frame or mapping");
    this.#args = [frame, base, offset, size];
    this.#maximum = maximum;
    this.#compiler = new Compiler(module);
    if (lock !== null && (lock < 0n || lock % 4n || lock + 4n > limit ||
        (lock < end && frame < lock + 4n) || (size && lock < offset + size && offset < lock + 4n)))
      throw new RangeError("Invalid Pulmu memory lock");
    // Forwarding is legal only when the Wasm import itself requires
    // private memory. A missing lock does not exclude other writers.
    const privateMemory = Object.prototype.toString.call(memory.buffer) === "[object ArrayBuffer]";
    if (privateMemory && lock !== null) throw new RangeError("A Pulmu lock requires shared memory");
    this.#options = { ...options, shared: lock !== null, privateMemory };
    this.memory = memory;
    this.frame = new BigUint64Array(memory.buffer, Number(frame), FRAME_BYTES / 8);
    this.frame[LOCK] = lock ?? 0n;
    this.frame[LOCK_MASK] = 0n;
    this.frame[MXCSR] = 0x1f80n;
    this.frame[FCW] = 0x37fn;
    this.frame[FTW] = 0xffffn;
    this.data = new Uint8Array(memory.buffer, Number(offset), Number(size));
  }

  load(code, base, longMode = true) {
    this.#run = undefined;
    this.#entries.clear();
    this.#compiler.load(code, base, longMode);
  }

  run(budget) {
    if (budget < 0n || budget >= (1n << 64n)) throw new RangeError("Invalid instruction budget");
    const frame = this.frame;
    frame[STOP] = frame[FAULT] = 0n;
    let retired = 0n;
    while (retired < budget) {
      if (!this.#run || frame[STOP] === 1n) {
        const pc = frame[PC], reason = this.#compiler.probe(pc);
        if (reason) {
          frame[STOP] = BigInt(reason);
          break;
        }
        if (this.#entries.has(pc)) throw new Error("Missing compiled entry");
        this.#entries.add(pc);
        const bytes = this.#compiler.compile(this.#entries, this.#maximum, this.#options);
        if (!bytes) throw new Error("Failed to compile a decoded instruction");
        this.#run = new WebAssembly.Instance(new WebAssembly.Module(bytes), {
          env: { memory: this.memory, ...this.#compiler.arithmetic },
        }).exports.f;
      }
      retired += BigInt.asUintN(64, this.#run(...this.#args, budget - retired));
      if (frame[STOP] !== 1n) break;
    }
    return retired;
  }

  put(index, value) { this.frame[index] = value; }
  get(index) { return this.frame[index]; }
  setFlags(flags) { writeFlags(this.frame, flags); }
  flags() { return readFlags(this.frame); }
  stop() { return Number(this.frame[STOP]); }
  fault() { return this.frame[FAULT]; }
  getData(index) { return this.data[index]; }
}
