// SPDX-License-Identifier: MIT
// Only tests instantiate this CPU. It has its own decoder, IR interpreter,
// register array and Memory64 accessors. It never accepts compiled entries.
import { readFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { runCommand } from "../../../lib/build-tools.js";
import { PC, STOP, FAULT, LOCK, LOCK_MASK, FRAME_BYTES } from "../../runtime/js/flat.mjs";

const root = resolve(import.meta.dirname, "../..");
const references = new Map(), adapters = new Map();

export function referenceModule(target = "wasm-gc") {
  if (!references.has(target)) {
    runCommand([process.env.MOON ?? "moon", "build", "reference/bridge", "--target", target, "--release", "--deny-warn"], root);
    const image = join(root, "_build", target, "release/build/reference/bridge/bridge.wasm");
    const module = new WebAssembly.Module(readFileSync(image));
    if (WebAssembly.Module.imports(module).length) throw Error("Reference CPU has host imports");
    references.set(target, module);
  }
  return references.get(target);
}

function adapter(vm, maximum, versioned) {
  const id = String(maximum) + "/" + Number(versioned);
  if (!adapters.has(id)) {
    const bytes = Uint8Array.from({ length: vm.memoryAdapter(maximum, versioned) }, (_, i) => vm.adapterByte(i));
    adapters.set(id, new WebAssembly.Module(bytes));
  }
  return adapters.get(id);
}

const FETCH = 4, OUTSIDE = 1n, TRUNCATED = 2n, CHANGED = 9n, FETCH_FAULT = 10n;
const PAGE = ~4095n;

export class ReferenceCpu {
  #space;
  #vm;
  #epoch;
  #wide;
  #lock;
  #mask;
  #pages = new Map();

  constructor({space, maximum, frame = 0n, lock = null, lockMask = 0n, versionedLocks = false, longMode = true}) {
    this.#space = space;
    this.#wide = longMode;
    this.frame = new BigUint64Array(space.memory.buffer, Number(frame), FRAME_BYTES / 8);
    space.reserve?.(frame, BigInt(FRAME_BYTES));
    if (lock !== null) space.reserve?.(lock, lockMask + (versionedLocks ? 8n : 4n));
    this.frame[LOCK] = this.#lock = lock ?? 0n;
    this.frame[LOCK_MASK] = this.#mask = lockMask;
    const vm = this.#vm = new WebAssembly.Instance(referenceModule()).exports;
    const {page,load,store,sync,restore,save} = new WebAssembly.Instance(adapter(vm, maximum, versionedLocks), {
      env: {memory: space.memory, page: space.page},
    }).exports;
    vm.bind(frame, lock !== null, versionedLocks, page, load, store, sync, restore, save);
  }

  bindFrame(frame) {
    this.#space.reserve?.(frame, BigInt(FRAME_BYTES));
    this.frame = new BigUint64Array(this.#space.memory.buffer, Number(frame), FRAME_BYTES / 8);
    this.frame[LOCK] = this.#lock;
    this.frame[LOCK_MASK] = this.#mask;
    this.#vm.bindFrame(frame);
  }

  invalidate() {
    this.#pages.clear();
    this.#vm.clearPages();
  }

  #fetch(pc, base) {
    const {page, memory} = this.#space, vm = this.#vm;
    const first = page(pc, FETCH);
    if (first === -1n) return 0;
    const next = base + 4096n;
    const last = next >= (1n << 64n) ? -1n : page(next, FETCH);
    const size = last === -1n ? 4096 : 4110;
    vm.beginCode(size);
    const code = new DataView(memory.buffer, Number(first), 4096);
    for (let i = 0; i < 4096; i += 16) {
      vm.putWords(i, code.getUint32(i,true), code.getUint32(i+4,true),
        code.getUint32(i+8,true), code.getUint32(i+12,true));
    }
    if (last !== -1n) {
      const tail = new Uint8Array(memory.buffer, Number(last), 14);
      for (let i = 0; i < tail.length; ++i) vm.putCode(4096+i, tail[i]);
    }
    vm.seal(base, Number(this.#wide));
    vm.keepPage();
    this.#pages.set(base, size);
    return size;
  }

  run(budget) {
    if (budget < 0n || budget >= (1n << 64n)) throw new RangeError("Invalid instruction budget");
    const frame = this.frame;
    frame[STOP] = frame[FAULT] = 0n;
    let retired = 0n;
    while (retired < budget) {
      const epoch = this.#space.epoch();
      if (epoch !== this.#epoch) {
        this.invalidate();
        this.#epoch = epoch;
      }
      const pc = frame[PC], base = pc & PAGE;
      const size = this.#pages.get(base) ?? this.#fetch(pc, base);
      if (!size) {
        frame[STOP] = FETCH_FAULT;
        frame[FAULT] = pc;
        break;
      }
      const n = BigInt.asUintN(64, this.#vm.runPage(base, budget - retired));
      retired += n;
      if (frame[STOP] === TRUNCATED && size === 4096) {
        frame[STOP] = FETCH_FAULT;
        frame[FAULT] = base + 4096n;
        break;
      } else if (frame[STOP] === CHANGED) {
        this.invalidate();
        frame[STOP] = 0n;
      } else if (frame[STOP] !== OUTSIDE) break;
      if (!n) throw Error("Reference CPU did not enter its starting block");
    }
    return retired;
  }
}
