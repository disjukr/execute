// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { PagedCpu } from "../../pulmu/runtime/js/paged.mjs";
import { bindEngine } from "../../pulmu/runtime/js/engine.mjs";
import { FRAME_BYTES, PC, STOP, FAULT, MXCSR, FCW, FSW, FTW, FOP, LOCK, LOCK_MASK, writeFlags } from "../../pulmu/runtime/js/flat.mjs";
import { ReferenceCpu } from "../../pulmu/reference/bridge/cpu.mjs";

const base = 0x420000n;
const stride = 16;

// Use the inspection export to exercise the generated body itself.
// Fast paths in the prepared stream would otherwise hide most forms.
function handlerCpu(execution, { memory, page }, wide) {
  const e = bindEngine(execution, { memory, page }, { shared:2 });
  const frame = new BigUint64Array(memory.buffer, 0, FRAME_BYTES / 8);
  return { frame, invalidate() {}, run(budget) {
    assert.equal(budget, 1n);
    const at = Number(frame[PC] - base);
    const ptr = e.reserveCode(15);
    new Uint8Array(e.state.buffer, ptr, 15).set(new Uint8Array(memory.buffer, 4096 + at, 15));
    frame[FAULT] = 0n;
    const result = e.inspectInstruction(0n, frame[PC], wide);
    const reason = result >> 1n;
    frame[STOP] = reason === 9n ? 0n : reason; // The store invalidates the window after retiring.
    return result & 1n;
  }};
}

function machine(execution, wide, handlersOnly = false, pack, sharedTapes = false) {
  const memory = new WebAssembly.Memory({ initial:1n, maximum:1n, address:"i64", shared:true });
  const space = { memory, tail:false, epoch:() => 1n, codeVersion:() => 1n, page(address, access) {
    const page = address & ~4095n;
    if (page === base && !(access & 2)) return 4096n;
    if (page === base + 4096n && space.tail && !(access & 2)) return 24576n;
    if (access & 4) return -1n;
    // A split operand must translate both halves. The following
    // virtual page comes *before* its predecessor in physical memory.
    if (page === 0x5000n) return 16384n;
    if (page === 0x6000n) return 12288n;
    return -1n;
  }};
  const options = { space, maximum:1n, longMode:wide, versionedLocks:true, lock:1024n, lockMask:448n };
  if (sharedTapes) {
    // Use two sets to force replacement by unrelated blocks. The
    // control word and table are outside every guest mapping.
    space.decodeControl = 2048n;
    new BigUint64Array(memory.buffer, 2048, 1)[0] = 32768n | 1n;
    options.trace = true;
  }
  // Only a package comparison has a compiler for its continuation
  // PCs. The two independent instruction machines have none.
  let cpu;
  if (pack) {
    cpu = new PagedCpu(pack.compiler, { ...options, execution, tier:1, deopt:true,
      pages:pack.pages, onInstall:pack.onInstall });
  } else if (handlersOnly) cpu = handlerCpu(execution, space, wide);
  else if (execution) cpu = new PagedCpu(undefined, { ...options, execution, tier:0 });
  else cpu = new ReferenceCpu(options);
  return { cpu, space, tail:Buffer.from(memory.buffer,24576,4096),
    frame:Buffer.from(memory.buffer,0,FRAME_BYTES), code:Buffer.from(memory.buffer,4096,4096),
    data:Buffer.from(memory.buffer,12288,8192), locks:new BigUint64Array(memory.buffer,1024,64) };
}

function* encodings(wide, full) {
  const prefixes = ["", "66", "67", "6467", "f0", "f3", "f2", "0f", "660f", "f20f", "f30f",
    "0f38", "660f38", "660f3a", "c5ed", "c4e27d", "66".repeat(14), "66".repeat(15)];
  if (wide) prefixes.push("48", "4d", "4866", "6648", "654f", "4c0f", "f34d0f", "f048");
  for (const prefix of prefixes) {
    for (const modrm of full ? [0, 4, 5, 0x43, 0x84, 0xc2, 0xfe, -1] : [-1])
      yield [prefix, modrm];
  }
  // Enumerate the addressing byte itself for loads, stores, groups,
  // shifts, scalar and packed operations and every x87 escape.
  for (const prefix of ["8b", "89", "678b", "80", "f7", "ff", "d3", "0f10", "660fef",
      "d8", "d9", "da", "db", "dc", "dd", "de", "df"]) yield [prefix, -1];
  if (full) for (const prefix of ["8b04", "8944", "8b84", "4f8b04", "f00fc104", "660f6f04"])
    yield [prefix, -1];
}

// In addition to the regular matrix, cover every opcode under each
// map and operand class. The final two loops vary the ModR/M byte
// and the immediate itself through all 256 values.
function* handlerEncodings(wide) {
  yield ["66".repeat(15), -1];
  const maps = ["", "0f", "0f38", "0f3a"];
  const prefixes = ["", "66", "f2", "f3", "67", "64", "f0", "f266", "f366", "6567", "f066", "6667"];
  if (wide) prefixes.push("48", "4d", "42", "45", "4b", "6648", "664f", "f34f", "f248",
    "f04d", "f048", "4d66", "676649");
  for (const prefix of prefixes) for (const map of maps) {
    for (let group=0; group<8; ++group) for (const rm of [0, 3, 4, 0xc0, 0xc1, 0xc4, 0xc7])
      yield [prefix+map, rm | (group<<3)];
  }
  for (const prefix of ["c5", "c4e1", "c4e2", "c421", "c402", "c4a1", "c462"]) {
    for (const vex of [0x78, 0x7c, 0xf8, 0xfc, 0xe8, 0xcd, 0xe1, 0xa1, 0xe5, 0xf9, 0xfd, 0x79, 0x7d, 0xfe]) {
      for (const modrm of [3, 0x14, 0x19, 0x83, 0xc1, 0xe7, 0xff]) yield [prefix+vex.toString(16), modrm];
    }
  }
  for (const prefix of ["", "66", "48", "6648"]) {
    for (let op=0xd8; op<0xe0; ++op) yield [prefix+op.toString(16), -1];
  }
  for (const prefix of ["", "66", "f2", "f3", "6648", "4c", "664d"]) {
    for (let op=0; op<256; ++op) for (const modrm of ["03", "c1", "c0", "e3"])
      yield [prefix+"0f3a"+op.toString(16).padStart(2,"0")+modrm, -1];
  }
}

// Compare the entire shared frame, including precise exits, the fault
// address, status flags and untouched register banks. Lock versions may
// differ. Neither CPU may return with any lock held.
function check(ref, engine, frame, init, label, budget = 1n) {
  function step(vm) {
    init.copy(vm.data);
    vm.cpu.frame.set(frame);
    let retired;
    try {
      retired = vm.cpu.run(budget);
    } catch (cause) {
      throw Error(label(), { cause });
    }
    for (let i=0; i<vm.locks.length; i+=8) {
      if (vm.locks[i] & 1n) assert.fail("held lock " + label());
    }
    return retired;
  }
  const expected = step(ref), actual = step(engine);
  if (actual !== expected) assert.equal(actual, expected, label());
  if (!engine.frame.equals(ref.frame)) {
    const at = ref.cpu.frame.findIndex((v,i) => engine.cpu.frame[i] !== v);
    assert.equal(engine.cpu.frame[at], ref.cpu.frame[at], label()+" slot="+at);
  }
  if (!engine.data.equals(ref.data)) {
    const at = ref.data.findIndex((v,i) => engine.data[i] !== v);
    assert.equal(engine.data[at], ref.data[at], label()+" byte="+at);
  }
  return ref.cpu.frame[STOP];
}

function initialState() {
  const frame = new BigUint64Array(FRAME_BYTES/8);
  frame[1] = 2n;
  frame[3] = 0x5ffdn;
  frame[4] = 0x6030n;
  frame[MXCSR] = 0x1f80n;
  frame[FCW] = 0x37fn;
  frame[FTW] = 0xffffn;
  frame[LOCK] = 1024n;
  frame[LOCK_MASK] = 448n;
  writeFlags(frame, 0x202n);
  return frame;
}

export function compareInstructions(execution, wide, full = false, {
  seed = 0x586d23a1, handlersOnly = false, sweep = false,
} = {}) {
  let state = seed;
  function random() {
    state = (Math.imul(state, 1664525) + 1013904223) >>> 0;
    return state;
  }
  const ref = machine(null, wide), engine = machine(execution, wide, handlersOnly);
  const init = Buffer.alloc(8192);
  const frame = initialState();
  const counts = {};
  for (const [hex, modrm] of sweep ? handlerEncodings(wide) : encodings(wide, full)) {
    const prefix = Buffer.from(hex,"hex");
    for (let i=0; i<init.length; i+=4) init.writeUInt32LE(random(),i);
    for (let offset=0; offset<4096; offset+=stride) {
      const bytes = ref.code.subarray(offset,offset+stride);
      for (let j=0; j<stride; j+=4) bytes.writeUInt32LE(random(),j);
      bytes.set(prefix);
      if (prefix.length < 15) bytes[prefix.length] = offset / stride;
      if (modrm >= 0 && prefix.length < 14) bytes[prefix.length+1] = modrm;
      bytes[15] = 0xcc;
    }
    ref.cpu.invalidate();
    engine.cpu.invalidate();
    ref.code.copy(engine.code);
    for (let offset=0; offset<4096; offset+=stride) {
      for (let i=0; i<16; ++i) frame[i] = 0x5000n + BigInt(random() & 4095);
      for (const [start, end] of [[26,58],[72,120]]) {
        for (let i=start; i<end; ++i) frame[i] = BigInt(random()) << 32n | BigInt(random());
      }
      frame[0] = BigInt(random()) | (wide ? BigInt(random()) << 32n : 0n);
      frame[1] = BigInt(random() >>> 30);
      frame[3] = [0x5000n,0x5fffn,0x6ffdn,0x7100n][(offset / stride) & 3];
      if (sweep) {
        frame[4] = 0x6040n;
        if (modrm < 0) frame[3] = 0x5020n;
        frame[FSW] = BigInt(random() & 0x7f00);
        frame[FTW] = BigInt(random() & 0xffff);
        frame[FOP] = BigInt(random() & 0x7ff);
      }
      frame[PC] = base + BigInt(offset);
      writeFlags(frame, 0x202n | BigInt(random() & 0xcd5));
      function label() {
        return (wide ? "amd64" : "i386") + " " + ref.code.subarray(offset,offset+15).toString("hex")
          + " seed=" + seed + " prefix=" + hex + " modrm=" + modrm + " offset=" + offset;
      }
      const status = check(ref,engine,frame,init,label);
      counts[status] = (counts[status] ?? 0) + 1;
    }
  }
  assert(counts[0] > 1000 && counts[3] && counts[4] && counts[5] && counts[7] && counts[8]);
}

export function compareFetchBoundaries(execution, wide) {
  const ref = machine(null, wide), engine = machine(execution, wide);
  const init = Buffer.alloc(8192, 0x5a), frame = initialState();
  const forms = ["660f7f442408", "0f8401020304", "0fb64304", "f0000b", "0f1f840000000000",
    wide ? "64678b0501020304" : "64678b060102",
    "d96c2410", "f30f104b04", "66".repeat(14)+"90", "66".repeat(15)+"90"];
  if (wide) forms.push("48b8feffffffffffffff", "4b81842400000010ffffffff", "65c4017e6f4cacfc", "c5edefcb");
  else forms.push("678b06ff80", "66678b4210");
  for (const hex of forms) {
    const code = Buffer.from(hex,"hex");
    for (let head=1; head<code.length; ++head) {
      for (const tail of [false,true]) {
        for (const vm of [ref,engine]) {
          vm.cpu.invalidate();
          vm.space.tail = tail;
          vm.code.fill(0xcc);
          vm.tail.fill(0xcc);
          code.copy(vm.code,4096-head,0,head);
          code.copy(vm.tail,0,head,head+14);
        }
        frame[PC] = base + 4096n - BigInt(head);
        const label = () => [wide ? "amd64" : "i386", hex, head, tail].join("/");
        const status = check(ref,engine,frame,init,label);
        if (!tail && code.length <= 15) {
          assert.equal(status, 10n, label());
          assert.equal(ref.cpu.frame[FAULT], base + 4096n, label());
        }
      }
    }
  }
}

// Reuse the CPUs across a whole DLL family, replacing the exact fetch
// window at the same virtual address. Only the 14-byte prefix is present
// for a continuation page, so terminate its unused suffix with INT3.
export function createPageComparison(execution, wide, compiler) {
  let page, installed;
  const packed = compiler && machine(execution,wide,false,{
    compiler,
    pages:{promotions:false,observe(code,_mode,_limit,receive,_shared,pc) {
      if (pc===base) {
        assert.deepEqual(Buffer.from(code),Buffer.from(page.source));
        receive(page.artifact);
      }
      return {publish(){},close(){}};
    }},
    onInstall(info) {
      if (info.tier===3) {
        ++installed;
        assert.deepEqual(info.starts,page.artifact.starts);
      }
    },
  });
  const ref = machine(null, wide), engine = machine(execution, wide);
  const init = Buffer.alloc(8192);
  const short = initialState(), long = initialState();
  for (let i=0; i<16; ++i) long[i] = 0x5100n + 0x40n * BigInt(i);
  long[4] = 0x6080n;
  long[8] = 17n;
  for (let i=0; i<init.length; i+=8) init.writeBigUInt64LE(0x5200n + BigInt(i & 2047), i);
  return (source, offsets, id, module) => {
    assert(source.length === 4096 || source.length === 4110, id);
    if (packed) {
      assert(module instanceof WebAssembly.Module,id);
      page={source,artifact:{module,starts:offsets,tier:3,deopt:true,cache:"aot"}};
      installed=0;
    }
    for (const vm of packed ? [ref,engine,packed] : [ref,engine]) {
      vm.cpu.invalidate();
      vm.space.tail = source.length > 4096;
      vm.code.set(source.subarray(0,4096));
      vm.tail.fill(0xcc);
      vm.tail.set(source.subarray(4096));
    }
    for (const offset of offsets) {
      assert(offset < 4096, id);
      short[PC] = long[PC] = base + BigInt(offset);
      check(ref,engine,short,init,() => id+" +"+offset+" single");
      check(ref,engine,long,init,() => id+" +"+offset+" slice",23n);
      if (packed) {
        check(ref,packed,short,init,() => id+" +"+offset+" AOT single");
        check(ref,packed,long,init,() => id+" +"+offset+" AOT slice",23n);
      }
    }
    if (packed) assert.equal(installed,1,id+" must install the packed page");
  };
}

// A single instruction cannot exercise re-entry at an overlapping PC,
// a partial transfer, or a flag consumer that starts the next slice.
// Revisit each block with different data and budgets on the same CPU.
export function comparePreparedBlocks(execution, wide, full = false, { sharedTapes = false } = {}) {
  let state = 0xc34f21;
  function random() {
    state = (Math.imul(state, 1664525) + 1013904223) >>> 0;
    return state;
  }
  const pick = n => (random() >>> 8) % n;
  const ref = machine(null, wide), engine = machine(execution, wide, false, undefined, sharedTapes);
  const init = Buffer.alloc(8192), frame = initialState();
  // EBX and EDI point at operands. EBP holds an indirect branch target.
  const bodies = [
    "8b0383c001", "8b0385c0", "89d089c6", "89c283c003", "31d001d0",
    "8b038b5304", "89038b07", "8b038907", "8b0389c6", "8903895304",
    "8903ffc9", "8b03", "8907", "8a2300e0", "0103", "661107", "5258",
    "0fb603", "83f800", "c1e203", "8d440a10", "0f10030f1107",
  ];
  if (wide) bodies.push("488b034885c0", "488903488b07", "488b03480307",
    "488903488953084889731048894f18", "488b03488b5308488b7310488b4b18");
  const budgets = [1, 2, 3, 4, 5, 6, 7, 10, 23, 64, 255, 512];
  const data = [0x5000, 0x5030, 0x5ff1, 0x5ffd, 0x6008, 0x6ffd, 0x7000];
  const address = () => BigInt(data[pick(data.length)]);
  const blocks = 32, width = 64;
  for (let graph = 0; graph < (full ? 2048 : 64); graph++) {
    for (let i = 0; i < init.length; i += 4) init.writeUInt32LE(random(), i);
    ref.code.fill(0xcc);
    const leaf = blocks * width;
    ref.code[leaf] = 0xc3;
    const target = () => pick(blocks) * width;
    for (let block = 0; block < blocks; block++) {
      let pc = block * width;
      const emit = hex => { pc += ref.code.write(hex, pc, "hex"); };
      function branch(op, destination) {
        emit(op);
        ref.code.writeInt32LE(destination - (pc + 4), pc);
        pc += 4;
      }
      for (let n = 1 + pick(3); n; --n) emit(bodies[pick(bodies.length)]);
      if (!pick(4)) {
        emit("89c2");
        branch("e8", leaf);
      }
      if (pick(5)) {
        branch("0f" + (0x80 + pick(16)).toString(16), target());
        branch("e9", target());
      } else emit("ffe5");
      assert(pc <= (block + 1) * width);
    }
    ref.cpu.invalidate();
    engine.cpu.invalidate();
    ref.code.copy(engine.code);
    for (let i = 0; i < 2 * blocks; ++i) {
      // Restart from the same PCs after releasing all bound operands.
      if (i === blocks && graph % 2) engine.cpu.park();
      frame[PC] = base + BigInt(i % blocks * width);
      frame[0] = BigInt(random()) | (wide ? BigInt(random()) << 32n : 0n);
      frame[1] = BigInt(pick(64));
      frame[2] = BigInt(random());
      frame[3] = address();
      frame[4] = 0x6040n;
      frame[5] = base + BigInt(pick(blocks) * width);
      frame[7] = address();
      writeFlags(frame, 0x202n | BigInt(random() & 0x8d5));
      const budget = BigInt(budgets[(graph + i) % budgets.length]);
      const label = () => (wide ? "amd64" : "i386") +
        " graph=" + graph + " sample=" + i + " budget=" + budget;
      check(ref, engine, frame, init, label, budget);
      if (sharedTapes && i === 0) {
        // Reopen a just-used start, then allow the rest of the graph
        // to compete for the same two sets in its own traversal order.
        engine.cpu.park();
        check(ref, engine, frame, init, label, budget);
      }
    }
  }
  if (sharedTapes) {
    const {tapeHits,tapeEvictions,tapePredicted,tapeBusy} = engine.cpu.transfers();
    assert(tapeHits > 0, "no shared decode hit");
    assert(tapeEvictions > 0, "no replacement under pressure");
    assert(tapePredicted > 0, "no hit in the predicted way");
    assert.equal(tapeBusy,0);
  }
}
