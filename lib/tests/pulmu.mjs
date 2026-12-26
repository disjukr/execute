// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import "./pulmu-fuzz.mjs";
import "./pulmu-global.mjs";
import "./pulmu-cycles.mjs";
import "./pulmu-images.mjs";
import { readFlags, writeFlags, XMM, STOP, FAULT } from "../../pulmu/runtime/js/flat.mjs";
import { base, dataVA, data, mapData, compare, hex, load, randomVectors, regs, reset } from "./pulmu-corpus.mjs";

test("BSWAP handles every register, preserves flags and zero-extends 32-bit results", () => {
  const values = Array(16).fill(0x80332211557799ffn);
  for (let r=0;r<16;++r) for (const wide of [false,true]) {
    const rex = 0x40 | (wide ? 8 : 0) | (r>>3);
    load(Buffer.from([rex,0x0f,0xc8+(r&7)]));
    reset(values,0xad7n);
    compare(1,1);
    assert.equal(regs[r],wide ? 0xff99775511223380n : 0xff997755n);
    assert.equal(readFlags(regs),0xad7n);
  }
  load(hex("48b8 0123456789abcdef 480fc8 490fcf 490fcf"));
  reset(values);
  compare(4,4);
});

let seed = 0x5eedf00d;
function random() {
  seed = (Math.imul(1664525, seed) + 1013904223) >>> 0;
  return seed;
}
function randomState() {
  reset(Array.from({length: 16}, () => BigInt(random()) << 32n | BigInt(random())),
    BigInt(0x202 | (random() & 0x108d5)));
}

test("iterative Fibonacci, all loop exits and short budgets", () => {
  load(hex("31c0 ba01000000 85c9 7409 4801d0 4892 ffc9 75f7 c3"));
  for (const n of [0, 1, 2, 5, 42, 93, 94, 200]) {
    for (let budget = 0; budget <= 4 * n + 8; ++budget) {
      reset([0n, BigInt(n)], 0x10ad7n);
      compare(budget,Math.min(budget,4+n*4));
    }
  }
  reset([0n, 42n]);
  compare(200,172);
  assert.equal(regs[0],267914296n);
  assert.equal(regs[16],base+20n);
});

test("block arguments across diamonds, loops with multiple blocks and cross-edges", () => {
  // INT3 is the final retired instruction and advances the reported PC.
  for (const [text, count] of [
    ["85c9 7405 4801d0 eb03 4829d0 48ffc0 cc", null],
    ["85c9 740b ffc9 7407 488d440801 ebf1 cc", null],
    ["eb02 0f0b 31c0 83c008 cc", 3],
    ["48ffc0 4889c1 4889d0 4889ca 4892 488d0512345678 cc", 6],
    ["90".repeat(160) + "cc", 160],
  ]) {
    load(hex(text));
    for (let i = 0; i < 128; i++) {
      randomState();
      regs[1] = BigInt(i % 7);
      assert.ok(compare(200,count===null ? undefined : count+1) > 0);
      if (count === null) assert.equal(regs[16], base + BigInt(hex(text).length));
    }
  }
});

test("all branch predicates, setcc, cmovcc and signed/unsigned widths", () => {
  for (let cc = 0; cc < 16; ++cc) {
    load(Buffer.from([0x0f, 0x40 + cc, 0xc1, 0x0f, 0x90 + cc, 0xc6,
      0x0f, 0x80 + cc, 3, 0, 0, 0, 0x48, 0xff, 0xc2, 0xcc]));
    for (let mask = 0; mask < 32; ++mask) {
      randomState();
      writeFlags(regs,0x202n | [1n, 4n, 64n, 128n, 2048n].reduce((v, flag, i) =>
        v | (mask & (1 << i) ? flag : 0n), 0n));
      const n = compare(4);
      assert.ok(n === 3 || n === 4);
    }
  }
  for (const text of ["86e0", "4086e0", "6691", "4190", "4863c2", "0fb6fc", "480fbec0",
    "66450fbfc2", "4d0fb7fc", "6689c2", "674f8d5cfc80", "4c8d1d78563412"]) {
    load(hex(text));
    for (let i = 0; i < 32; ++i) {
      randomState();
      compare(1, 1);
    }
  }
});

test("a fused CMP preserves all flags and the signed or unsigned order at every width", () => {
  for (const [width,cmp] of [[8,"38cc"],[16,"6639c8"],[32,"39c8"],[64,"4839c8"]]) {
    const sign = 1n << BigInt(width - 1);
    const limits = [0n,1n,sign-1n,sign,sign+1n,2n*sign-1n];
    for (const cc of [2,3,6,7,12,13,14,15]) {
      for (const op of [[0x0f,0x90+cc,0xc2],[0x48,0x0f,0x40+cc,0xda]]) {
        load(Buffer.concat([hex(cmp),Buffer.from(op)]));
        for (const x of limits) for (const y of limits) {
          reset([width === 8 ? x<<8n : x,y,31n,44n],0x10ad7n);
          compare(2,2);
        }
      }
    }
  }
});

test("integer flags on boundary inputs, including carry and partial registers", () => {
  const limits = [0n, 1n, 15n, 0x7fn, 0x80n, 0xffn, 0x7fffn, 0x8000n, 0xffffn,
    0x7fffffffn, 0x80000000n, 0xffffffffn, (1n << 63n) - 1n, 1n << 63n, (1n << 64n) - 1n];
  for (const op of [0, 8, 16, 24, 32, 40, 48, 56, 0x84]) {
    for (const prefix of [[], [0x66], [0x48], [0x41]]) {
      const byte = prefix.length === 0;
      load(Buffer.from([...prefix, op + (byte ? 0 : 1), 0xc8]));
      for (const a of limits) for (const b of limits) for (const cf of [0n, 1n]) {
        reset([a, b], 0xad6n | cf);
        regs[8] = a;
        compare(1, 1);
      }
    }
  }
});

test("shifts and rotates include masked counts, through-carry, AH and 32-bit zero extension", () => {
  for (const [prefix,op,rm] of [["",0xd2,0],["",0xd2,4],["66",0xd3,0],["",0xd3,0],["48",0xd3,0]]) {
    for (let mode = 0; mode < 8; ++mode) {
      load(Buffer.concat([hex(prefix),Buffer.from([op, 0xc0 | (mode << 3) | rm])]));
      for (let count = 0; count < 256; ++count) for (const cf of [0n,1n]) {
        randomState();
        regs[1] = BigInt(count);
        writeFlags(regs,(readFlags(regs) & ~1n) | cf);
        compare(1, 1);
      }
    }
  }
  for (const text of ["d0c4", "66d1d8", "c0e017", "c1f91f", "49c1ca3f", "48d1f8", "c1e020", "48d3e1"]) {
    load(hex(text));
    for (let i = 0; i < 64; ++i) {
      randomState();
      compare(1, 1);
    }
  }
});

test("multiply checks full precision and preserves unaffected flags", () => {
  const edges = [0n,1n,-1n,2n,-2n,0x7fffn,0x8000n,0x7fffffffn,-0x80000000n,0xffffffffn,
    1n << 32n, -1n << 32n, (1n<<63n)-1n, 1n<<63n];
  for (const text of ["660fafc1","0fafc1","480fafc1","666bc1fe","6669c10080",
    "6bc17f","486bc180","4869c1ffffffff","4869c100000080","480fafc0",
    "f6e1","f6e4","f6e9","66f7e1","66f7e9","f7e1","f7e9","48f7e1","48f7e9","48f7e2","48f7e8"]) {
    load(hex(text));
    for (const a of edges) for (const b of edges) {
      reset([a,b,b],0xad7n);
      compare(1,1);
    }
    for (let i = 0; i < 1024; ++i) {
      randomState();
      if (i & 1) regs[1] = BigInt.asIntN(i % 64 + 1, regs[1]);
      compare(1,1);
    }
  }
  for (const text of ["6698","98","4898","6699","99","4899"]) {
    load(hex(text));
    for (const a of edges) {
      reset([a,0n,-1n]);
      compare(1,1);
    }
  }
});

test("seeded differential corpus of integer basic blocks", () => {
  const one = [0, 2, 8, 10, 16, 18, 24, 26, 32, 34, 40, 42, 48, 50, 56, 58, 0x84, 0x86, 0x88, 0x8a];
  for (let sample = 0; sample < 256; ++sample) {
    const count = 1 + random() % 31;
    const bytes = [];
    for (let op = 0; op < count; ++op) {
      const p = random() >>> 28;
      if (p === 0) bytes.push(0x66);
      if (p >= 4) bytes.push(0x40 | (random() >>> 28));
      const modrm = 0xc0 | (random() >>> 26);
      switch (random() >>> 29) {
        case 0: bytes.push(0x83, modrm, random() & 255); break;
        case 1: bytes.push(0xff, modrm & 0xcf); break;
        case 2: bytes.push(0xf7, 0x10 | (modrm & 0xcf)); break;
        case 3: bytes.push(0x0f, 0x40 | (random() >>> 28), modrm); break;
        default: bytes.push(one[random() % one.length] + (random() >>> 31), modrm);
      }
    }
    load(Buffer.from(bytes));
    for (let round = 0; round < 16; ++round) {
      randomState();
      compare(count, count);
    }
  }
});

function vectorState() {
  randomState();
  randomVectors(()=>BigInt(random()) << 32n | BigInt(random()));
}

test("MOVMSK and PMOVMSKB preserve XMM inputs and pack lane sign bits into a zero-extended GPR", () => {
  for (const [text,width] of [["450f50df",32],["66450f50df",64],["66450fd7df",8]]) {
    load(hex(text)); // r11d, xmm15
    for (let lane=0;lane<128/width;++lane) {
      vectorState();
      const bit = width*(lane+1)-1;
      regs[XMM+30] = regs[XMM+31] = 0n;
      regs[XMM+30+(bit>>6)] = 1n << BigInt(bit & 63);
      compare(1,1);
      assert.equal(regs[11],1n << BigInt(lane));
    }
  }
  load(hex("660fefc0 660fd7c0 660f50c8 0f50d0"));
  vectorState();
  compare(4,4);
});

test("PREFETCH hints never turn inaccessible or noncanonical addresses into faults", () => {
  for (const opcode of ["0f1801","0f1809","0f1811","0f1819","0f0d09","410f184b08"]) {
    load(hex("48ffc0 "+opcode+" 4811d0"));
    for (const address of [0n,1n << 48n,-1n]) {
      randomState();
      regs[1] = regs[11] = address;
      compare(3,3);
    }
  }
});

test("legacy XMM writes preserve YMM upper halves and merge or clear scalar lanes", () => {
  for (const text of [
    "0f10c1","0f11c8","660f28c1","450f29fe","660f6fc1","f30f7fc1",
    "f30f10c1","f30f11c1","f20f10c1","f20f11c1","660fd6c1","f30f7ec1",
    "660f6ec1","664d0f6ef8","660f7ec1","664d0f7ef8",
    "660fefc0","66450feffe","0f54c1","0f55c1","660f56c1","0f57c1",
    "660fdbc1","660fdfc1","660febc1","660fefc1",
    "0f50c1","660f50c1","660fd7c1","4d0f50fe","664d0f50fe","664d0fd7fe",
  ]) {
    load(hex(text));
    for (let i=0;i<32;++i) {
      vectorState();
      compare(1,1);
    }
  }
});

function loop(text, branch = 0x75) {
  const body = hex(text);
  load(Buffer.concat([body, Buffer.from([branch, -body.length - 2, 0xcc])]));
}

test("affine loop proofs cover upward and downward strides, wraps, and live carry", () => {
  const edges = [0n, 1n, 2n, 15n, 16n, 17n, 31n, 32n, 33n, 100n,
    0xfffffffen, 0xffffffffn, 0x10000000fn, 0xffffffffffffffffn];
  for (const text of [
    "4801c8 4883c003 ffc9", // 64-bit sum, 32-bit countdown
    "4801c8 48ffc9", "4801c8 48ffc1 4839d1", "01c8 ffc1 39d1",
    "4801c8 4883e902", "4801c8 4883c104", "01c8 83c108 39d1",
    "8d4440fe 83e901", "488d0440 48ffc9", "48ffc9", "ffc1",
    "48ffc8 488d1c18 48ffc9", "4801c8 4889d0 4801da 4883e901 4885c9",
  ]) {
    loop(text);
    for (const value of edges) {
      for (const budget of [1, 3, 31, 61, 62, 63, 64, 65, 66, 127, 128, 129, 256, 777]) {
        randomState();
        regs[1] = value;
        regs[2] = 32n;
        const retired = compare(budget);
        if (budget > 10) assert.ok(retired);
      }
    }
  }
});

test("ordered loop bounds include moving limits, signed edges and non-unit strides", () => {
  const edges = [0n,1n,2n,4n,31n,63n,64n,511n,0x7fffffffn,0x80000000n,0xffffffffn,
    0x100000000n,0x7fffffffffffffffn,0x8000000000000000n,0xffffffffffffffffn];
  // JB/JAE/JBE/JA and JL/JGE/JLE/JG. Both operands can move or wrap.
  for (const cc of [0x72,0x73,0x76,0x77,0x7c,0x7d,0x7e,0x7f]) {
    for (const body of [
      "4801c8 4883c104 4839d1",
      "4801c8 4883e908 4883c203 4839d1",
      "01c8 83c104 83ea02 39d1",
      "01c8 83c104 81f900010000",
      "4831c8 4883e903 4839d1",
      "0fafc0 83c103 83c202 39d1",
    ]) {
      loop(body,cc);
      for (const start of edges) for (const gap of [-51n,-4n,-1n,0n,1n,4n,51n,252n]) {
        randomState();
        regs[1] = start;
        regs[2] = start + gap;
        compare(32 + random()%768);
      }
    }
  }
});

test("ordered loops preserve changing strides on both sides of the actual branch", () => {
  for (const body of [
    "4801d9 4839d1", // stride in RBX
    "4831da 48ffc1 4839d1", // nonlinear bound
    "48ffc1 4839d1 4831db", // intervening flag write
    "48ffc1 488b02 4839d1", // observable read
    "4883c104 4839d1 4883c302", // Jcc uses ADD flags
  ]) {
    loop(body,0x7c);
    reset([4n,0n,dataVA,1n]);
    compare(512);
  }
});

test("nonlinear register updates respect short and long polling intervals", () => {
  for (const text of [
    "4831d0 48ffc9",
    "0fafc0 39d8 0f4cd8 83c101 81f980000000", // min of squared values
    "89c3 c1e305 31d8 48c1ca07 ffc9",
    "0fafc2 09d3 87c2 4883e901",
    "48f7d0 48c1e808 48ffc1 4839d1",
  ]) {
    loop(text);
    for (const n of [0n,1n,2n,3n,15n,44n,125n,126n,127n,128n,0xffffffffn,0xffffffffffffffffn]) {
      for (const budget of [1,4,16,31,47,61,62,63,64,65,127,160,509,2048]) {
        randomState();
        regs[1] = n;
        regs[2] = 137n;
        compare(budget);
      }
    }
  }
});

test("loops preserve observable operations and carry across back edges", () => {
  for (const text of [
    "4811d0 ffc9", // carry consumed across the back edge
    "488b02 ffc9", "488902 ffc9", // memory effects
    "4801c8 4801d1", // stride depends on a runtime input
    "4831d1 48ffc9", // nonlinear counter
    "0fafc3 4889c1 4883f90c", // nonlinear value feeds the test
    "4889d8 01d3 ffc9", // zero extension feeds a 64-bit consumer
  ]) {
    loop(text);
    reset([1n, 80n, dataVA, 4n], 0x203n);
    compare(500);
  }
});

test("seeded nonlinear loops preserve aliased registers and flags", () => {
  const pool = ["0fafc2","4831d8","c1e803","4889d3","0fb6d4","4839c3 480f4cda",
    "21c2","48c1c30b","480fafda","87d8","09da","0fafd8","486bd3fb","4892","8d1442"];
  for (let trial=0; trial<128; ++trial) {
    const count = 1 + (random()>>>29);
    let text = "";
    for (let i=0; i<count; ++i) text += pool[random() % pool.length]+" ";
    loop(text+"4831c2 48ffc9");
    for (let i=0; i<20; ++i) {
      randomState();
      regs[1] = BigInt(1 + random()%220);
      compare(1 + random()%1500);
    }
  }
});

test("seeded affine recurrences agree for random matrices and arbitrary budgets", () => {
  const pool = ["01d0","29d8","01c3","29da","8d0440","8d544302","8d5c50fe",
    "83c07f","83ea80","87d8","89d3","01c8","29ca","ffcb","ffc0"];
  for (let trial = 0; trial < 200; ++trial) {
    const prefix = trial % 2 ? "48" : "";
    const count = 1 + (random() >>> 28);
    let text = "";
    for (let i = 0; i < count; ++i) text += prefix + pool[random() % pool.length] + " ";
    text += (trial & 2 ? "48" : "") + "ffc9";
    loop(text);
    for (let i = 0; i < 20; ++i) {
      randomState();
      const trips = 1 + random() % 200;
      regs[1] = BigInt(trips);
      const budget = 1 + random() % 1024;
      const cost = count + 2;
      compare(budget, Math.min(budget,cost*trips+1));
    }
  }
});

const view = new DataView(data.buffer, data.byteOffset, data.length);
const sp = dataVA + 0x800n;
const destination = 0x140003000n;
const fib=hex("31c0 ba01000000 85c9 7409 4801d0 4892 ffc9 75f7 c3");

test("an interior entry follows a backward edge and preserves the caller's flags", () => {
  load(hex("cc 4801d0 ffc9 75f9 cc"),4);
  for (let budget=0;budget<=74;++budget) {
    reset([1n,25n,3n]);
    compare(budget,budget);
  }
  assert.equal(regs[0],73n);
  assert.equal(regs[16],base+8n);
});

test("a backward jump keeps RIP-relative operands, return addresses and fault PCs", () => {
  load(hex("cc 488d0508000000 e8f4ffffff ebf2"),13);
  for (const rights of [1,3]) {
    mapData(dataVA,rights);
    reset([0n,0n,0n,0n,sp]);
    compare(3,rights===1?2:3);
    assert.equal(regs[0],base+16n);
    assert.equal(regs[16],base+(rights===1?8n:1n));
  }
  assert.equal(view.getBigUint64(0x7f8,true),base+13n);
  load(hex("cc ffc0 ebfb"),1);
  reset();
  compare(2,2);
  assert.equal(regs[16],base);
});

test("XMM memory transfers validate all bytes and keep exact state on a side exit", () => {
  for (const [text, count, aligned] of [
    ["0f1001 0f114110",2,false], ["f30f6f01 f30f7f4110",2,false],
    ["f30f1001 f30f114110",2,false], ["f20f1001 f20f114110",2,false],
    ["f30f7e01 660fd64110",2,false], ["66480f6e01 66480f7e4110",2,false],
    ["0f2801 0f294110",2,true], ["660f2801 660f294110",2,true],
    ["660f6f01 660f7f4110",2,true], ["660fef01 660fdb4110 0f574120",3,true],
    ["660fefc0 0f1101 0f280a",2,false],
  ]) {
    load(hex(text));
    for (let i=0;i<32;++i) {
      vectorState();
      for (let j=0;j<64;++j) data[j] = random() >>> 24;
      regs[1] = dataVA + BigInt(aligned ? 0 : i%16);
      regs[2] = 0x33333000n;
      compare(count,count);
    }
  }
  for (const text of ["0f2801","0f2901","660f6f01","660f7f01","660fef01"]) {
    load(hex(text));
    vectorState();
    regs[1] = dataVA+1n;
    compare(1,0);
  }
  load(hex("0f1101"));
  vectorState();
  regs[1] = dataVA+4081n;
  compare(1,0);
});

test("context capture merges live arithmetic flags, MXCSR and read-only segment selectors", () => {
  load(hex("9c c74130 0f001000 0fae5934 8c4938 8c593a 8c413c 8c613e 8c6940 8c5142 8f4144"));
  for (const flags of [0x202n,0x204ed7n,0x3108d7n]) {
    // The saved user context has no virtual interrupt state.
    reset([],flags & ~0x180000n);
    regs[1] = dataVA;
    regs[4] = sp;
    data.fill(0xcc);
    compare(10,10);
    assert.equal(regs[4],sp);
    assert.equal(view.getBigUint64(0x44,true),(flags & 0x247fd5n) | 2n);
  }
  // An explicit CPU frame can also supply VIP. PUSHFQ preserves it
  // while clearing VM and RF in the copy on the stack.
  reset([0n,dataVA,0n,0n,sp],0x3108d7n);
  compare(10,10);
  assert.equal(view.getBigUint64(0x44,true),0x3008d7n);
  for (const [bytes,count] of [
    ["4801d0 9c 59",3],["29d0 669c 6659",3],["31c9 9c 488f0424",3],
    ["ffc9 66489c 66418f00",3],["8cc0 668cc9 4d8ce3 418cd6 8cd8 8cea",6],
    ["9c 8f442410",2],["669c 668f442402",2],["9c 8fc4",2],
  ]) {
    load(hex(bytes));
    for (let i=0;i<32;++i) {
      randomState();
      regs[4] = sp;
      regs[8] = dataVA+512n;
      compare(count,count);
    }
  }
});

test("a failed POP store recovers the original RSP and committed PUSHF bytes", () => {
  load(hex("4801d0 9c 8f01"));
  for (const bad of [0n,dataVA+4092n,base,1n<<48n]) {
    randomState();
    regs[1] = bad;
    regs[4] = sp;
    compare(3,2);
    assert.equal(regs[4],sp-8n);
    assert.equal(regs[16],base+4n);
  }
  load(hex("9c"));
  reset();
  regs[4] = dataVA+1n;
  compare(1,0);
});

test("full functions return through the guest stack, with exact RSP and RIP", () => {
  for (const [bytes, count] of [
    [fib, 173],
    [hex("55 4889e5 4883ec20 48894df8 488b45f8 4883c420 5d c3"), 8],
    [hex("4150 6aff 5b 4158 68fefefefe 58 c21000"), 7],
    [hex("6651 665a c3"), 3],
  ]) {
    load(bytes);
    randomState();
    regs[1] = 42n;
    regs[4] = sp;
    view.setBigUint64(0x800, destination, true);
    compare(1000, count);
    assert.equal(regs[16], destination);
    assert.equal(regs[4], sp + (bytes.at(-1) === 0xc3 ? 8n : 24n));
  }
});

test("near calls check the target and preserve the caller's stack ordering", () => {
  for (const [text, count, target] of [
    ["e800000000",1,base+5n], ["e8fbffffff",1,base],
    ["66e805000000",1,base+11n], ["4889c1 ffd1",2,destination],
    ["ffd4",1,sp], ["ff5424f8",1,destination], ["66ff10",1,destination],
    ["ff7424f8 58 ffd0",3,destination],
  ]) {
    const bytes = hex(text);
    load(bytes);
    reset([text === "66ff10" ? sp-8n : destination,0n,0n,0n,sp],0x10ad7n);
    view.setBigUint64(0x7f8,destination,true);
    compare(count,count);
    assert.equal(regs[16],target,text);
    assert.equal(regs[4],sp-8n,text);
    assert.equal(view.getBigUint64(0x7f8,true),base+BigInt(bytes.length),text);
  }
  for (const [text, target, rsp] of [
    ["ffd0",0x800000000000n,sp],
    ["ff10",dataVA+4094n,sp],
    ["e801000000",destination,dataVA+4n],
  ]) {
    load(hex("ff c1 " + text));
    reset([target,1n,0n,0n,rsp]);
    compare(100,1);
    assert.equal(regs[4],rsp);
    assert.equal(regs[16],base+2n);
  }
});

test("tail branches and escaping conditional edges retain fallthrough and exact faults", () => {
  for (const [text,target] of [["ebfc",base-2n],["e90b100000",base+0x1010n],
    ["ffe0",destination],["66ffe0",destination],["ff2424",destination],["66ff2424",destination]]) {
    load(hex(text));
    reset([destination,0n,0n,0n,sp]);
    view.setBigUint64(0x800,destination,true);
    compare(10,1);
    assert.equal(regs[16],target);
  }
  for (const text of ["85c0 75f8 ffc0", "85c0 0f8500100000 ffc0"]) {
    load(hex(text));
    for (const v of [0n,1n]) {
      reset([v]);
      compare(v ? 2 : 3,v ? 2 : 3);
    }
  }
});

test("ordered loads, stores, partial writes, RMW, FS/GS and indexed addresses", () => {
  for (const [text, count] of [
    ["488901 488b11 480111 488b01 482901 488b19", 6],
    ["884101 66895102 894104 488b01 0fb64101 480fbf5102", 6],
    ["4c8944d120 4c0f454cd120 0f94441111 80c101 833901", 5],
    ["65 488b4108 64 48894118 65 488d4108", 3],
    ["67488901 67488b4901", 2],
    ["480f4401 480f4511", 2],
    ["48c12106 66d139 d011 c00100 480faf01 486b11ff", 6],
    ["48d321 480faf01 c00108", 3],
    ["48f721 48f729 66f721 f629", 4],
    ["488b01 488911 488b19 488901 488b09", 5],
  ]) {
    load(hex(text));
    for (let i = 0; i < 64; ++i) {
      randomState();
      regs[1] = dataVA + 128n + BigInt(i);
      regs[2] = 5n;
      regs[24] = 0x100n;
      regs[25] = 0x200n;
      for (let j = 0; j < 256; j++) data[128 + j] = random() >>> 24;
      compare(count, count);
    }
  }
});

test("locked arithmetic, implicit exchanges and compare-exchange use actual old values and flags", () => {
  for (const [prefix,byte] of [["",true],["66",false],["",false],["48",false]]) {
    const op = n => (n+Number(!byte)).toString(16).padStart(2,"0");
    const rm = byte ? "21" : "11"; // AH or DX/EDX/RDX, [RCX]
    for (const instruction of [
      ...[0x00,0x08,0x10,0x18,0x20,0x28,0x30].map(n => "f0"+prefix+op(n)+rm),
      ...["01","09"].map(mod => "f0"+prefix+op(0xfe)+mod),
      "f0"+prefix+op(0xf6)+"11", "f0"+prefix+"0f"+op(0xb0)+rm,
      "f0"+prefix+"0f"+op(0xc0)+rm, "f0"+prefix+op(0x86)+rm, prefix+op(0x86)+rm,
      "f0"+prefix+(byte ? "802901" : "832901"),
    ]) {
      load(hex(instruction));
      for (let i=0;i<48;++i) {
        randomState();
        regs[1] = dataVA;
        if (i%4 === 0) regs[2] = 0xffffffffffffffffn;
        view.setBigUint64(0,[regs[0],regs[2],0n,1n,0xffffffffffffffffn,regs[7]][i%6],true);
        compare(1,1);
      }
    }
  }
});

test("a failed access commits the prefix once, resumes before the faulting op", () => {
  const missing = 0x33333000n;
  load(hex("48ff01 4801d0 488b1a 48ff01"));
  view.setBigUint64(0, 5n, true);
  reset([0xffffffffffffffffn, dataVA, missing]);
  compare(100, 2);
  assert.equal(regs[16], base + 6n);
  assert.equal(view.getBigUint64(0, true), 6n);
  compare(1,0);
  assert.equal(regs[FAULT], missing);
  assert.equal(view.getBigUint64(0, true), 6n);
});

test("TLB checks can be shared within a block without caching guest data or widening access", () => {
  // Keep the same register inputs, changing only the last address.
  load(hex("488b01 48891a 4801f8 488b31"));
  view.setBigUint64(0,12n,true);
  reset([0n,dataVA,dataVA,43n,sp,0n,0n,1n]);
  compare(4,4);
  assert.equal(regs[0],13n);
  assert.equal(regs[6],43n);
  // A one-byte read proves neither the full width nor the right to write.
  load(hex("8a01 488b19"));
  reset([0n,dataVA+4095n]);
  compare(2,1);
  const ro = 0x42001000n;
  load(hex("488b01 8801"));
  mapData(ro,1);
  reset([0n,ro]);
  compare(2,1);
});

test("a cold side exit recovers dead flags from the original load after an aliasing store", () => {
  // mov rax,[rcx] / imul rax,rbx / mov [rcx],rdi / mov r9,[rdx] / xor eax,eax
  load(hex("488b01 480fafc3 488939 4c8b0a 31c0"));
  for (let i = 0; i < 128; ++i) {
    randomState();
    regs[1] = dataVA;
    regs[2] = i & 1 ? dataVA : 0x33333000n;
    regs[3] = 3n;
    const operand = i & 2 ? 1n : 1n << 62n;
    regs[7] = operand === 1n ? 1n << 62n : 1n;
    view.setBigUint64(0,operand,true);
    compare(5,i & 1 ? 5 : 3);
    if (!(i & 1)) {
      assert.equal(regs[0],operand * 3n);
      assert.equal(readFlags(regs) & 0x801n,operand === 1n ? 0n : 0x801n);
    }
  }
});

test("a guard in a later loop iteration restores loop-carried flags and registers", () => {
  // add rax,[rcx] / add rcx,8 / dec edx / jnz. Only two elements fit.
  load(hex("480301 4883c108 ffca 75f5 cc"));
  view.setBigUint64(4080, 0x7fffffffffffffffn, true);
  view.setBigUint64(4088, 3n, true);
  reset([1n, dataVA + 4080n, 5n]);
  compare(100, 8);
  assert.equal(regs[16], base);
  assert.equal(regs[1], dataVA + 4096n);
  assert.equal(regs[0], 0x8000000000000003n);
});

test("NUL scans preserve every byte/word exit, offset, flag and budget boundary", () => {
  for (const [unit, text] of [
    [1,"807c010100 488d4001 75f5"],
    [2,"66837c010200 488d4002 75f4"],
  ]) {
    load(hex(text));
    for (const start of [0,1,7,15,4058,4080,4081,4094]) {
      const room = Math.floor((4096-start)/unit);
      for (let n = 0; n <= Math.min(room,48); ++n) {
        data.fill(0x80);
        if (n<room) data.fill(0,start+unit*n,start+unit*(n+1));
        if (unit === 2 && n) data[start+unit*(n-1)] = 0; // nonzero high byte
        for (const budget of [2,3,23,24,25,47,48,49,96,191]) {
          randomState();
          regs[0] = -BigInt(unit);
          regs[1] = dataVA + BigInt(start);
          const count=3*Math.min(n+1,room);
          compare(Math.min(budget,count), Math.min(budget,count));
        }
      }
    }
    reset([-BigInt(unit),dataVA]);
    mapData(dataVA,0);
    compare(1,0);
    reset([-BigInt(unit),0x800000000000n]);
    compare(100,0);
  }
});

const findByte = "0fbe10 39d1 740a 4883c001 84d2 75f1";
const findWord = "0fb708 6639d1 740b 4883c002 6685c9 75ef";
const lastByte = "440fbe01 4439c2 480f44c1 4883c101 4585c0 75ec";
const lastWord = "440fb701 664139d0 480f44c1 4883c102 664585c0 75ea";

test("first and last character searches preserve misses, matches and the full register state", () => {
  for (const [text,unit,last,needle] of [[findByte,1,false,1],[findWord,2,false,2],[lastByte,1,true,2],[lastWord,2,true,2]]) {
    load(hex(text));
    const index = last ? 1 : 0;
    const target = unit === 1 ? -1n : 0xac00n;
    for (const at of [0,3,4061,4080,4081,4094]) {
      const start = dataVA+BigInt(at);
      const room = Math.floor((4096-at)/unit);
      const n = Math.min(room,39);
      const put = (i,x) => {
        if (i >= room) return;
        if (unit === 1) data[at+i] = Number(x);
        else view.setUint16(at+i*2,Number(x),true);
      };
      for (const pos of [0,1,6,7,8,13,14,16,39,43]) {
        data.fill(0x81);
        put(pos,target);
        put(pos+9,target);
        put(n,0);
        for (const value of [target,0n,123n,0xffn]) {
          for (const budget of [2,3,5,6,41,42,47,48,49,64,96,187,300]) {
            randomState();
            regs[index] = start;
            regs[needle] = value;
            if (last) regs[0] = 0n;
            const hit = value === target && pos < n;
            const stops = !last && (hit || (value === 0n && n < room));
            const count = stops ? (hit ? pos : n)*6+3 : Math.min(n+1,room)*6;
            compare(Math.min(budget,count), Math.min(budget,count));
            if (last && budget >= count) {
              const result = value === 0n && n < room ? n : hit ? pos + (pos+9 < n ? 9 : 0) : -1;
              assert.equal(regs[0],result < 0 ? 0n : start+BigInt(result*unit));
            }
          }
        }
      }
    }
    reset();
    regs[index] = dataVA;
    mapData(dataVA,0);
    compare(1,0);
  }
});

const memchr = "381f 740c 4883c701 4883c6ff 75f2";
const strnlen = "803800 740d 4883c001 4883c7ff 75f1";
const wcsnlen = "66833c4700 7410 4883c001 4839c6 75f0";

test("counted SIMD searches preserve exact pointer, count and page boundaries", () => {
  for (const text of [memchr,strnlen,wcsnlen]) {
    load(hex(text));
    const unit = text === wcsnlen ? 2 : 1;
    for (const at of [0,7,4057,4080,4081,4095]) {
      const start = dataVA+BigInt(at);
      const room = Math.floor((4096-at)/unit);
      for (const limit of [1,7,8,9,14,15,16,31,65]) {
        for (const pos of [0,6,7,8,14,15,limit-1,limit,limit+1,77]) {
          data.fill(text === memchr ? 0 : 0x80);
          if (pos < room) data.fill(text === memchr ? 0xda : 0,at+unit*pos,at+unit*(pos+1));
          for (const budget of [0,2,4,5,36,39,40,41,64,80,192,400]) {
            randomState();
            if (text === memchr) {
              regs[7] = start;
              regs[6] = BigInt(limit);
              regs[3] = 0x5476dan;
            } else if (text === strnlen) {
              regs[0] = start;
              regs[7] = BigInt(limit);
            } else {
              const first = budget & 1 ? -4n : 7n;
              regs[0] = first;
              regs[7] = start-2n*first;
              regs[6] = first+BigInt(limit);
            }
            const count = pos < Math.min(limit,room) ? pos*5+2 : Math.min(limit,room)*5;
            compare(Math.min(budget,count), Math.min(budget,count));
          }
        }
      }
    }
  }
});

const boundedScan = "0fb60c07 380c03 720f 7714 4883c001 4839c6 75ec";
const bytePair = "3a02 7511 4883c201 0fb601 4883c101 84c0 75ed";
const wordPair = "663b02 7512 4883c202 0fb701 4883c102 6685c0 75eb";

test("bounded comparisons stop on the first unequal unsigned byte or the exact count", () => {
  load(hex(boundedScan));
  for (const [a,b] of [[1,577],[4080,1],[0,4063],[321,321]]) {
    const room = Math.min(4096-Math.max(a,b),41);
    for (let n=1;n<=room;++n) for (const mismatch of [0,1,2]) {
      data.fill(0);
      if (mismatch) data[(mismatch === 1 ? a : b)+n-1] = 0xff;
      for (const budget of [2,3,4,7,55,56,57,64,120,400]) {
        randomState();
        regs[0] = 7n;
        regs[3] = dataVA + BigInt(b)-7n;
        regs[6] = BigInt(n)+7n;
        regs[7] = dataVA + BigInt(a)-7n;
        const count = 7*n - (mismatch && a!==b ? 5-mismatch : 0);
        compare(Math.min(budget,count), Math.min(budget,count));
      }
    }
  }
  // First and second probes can fail independently at the next page.
  for (const [a,b,completed] of [[4085,1,0],[0,4085,1]]) {
    data.fill(42);
    reset([0n,0n,0n,dataVA+BigInt(b),0n,0n,12n,dataVA+BigInt(a)]);
    compare(1000,77+completed);
  }
});

test("string comparisons check both windows, keep the live first value and stop at NUL", () => {
  for (const [unit,text] of [[1,bytePair],[2,wordPair]]) {
    load(hex(text));
    for (const [a,b] of [[7,513],[1,4063],[4059,2]]) {
      const room = Math.min(Math.floor((4096-Math.max(a,b))/unit),41);
      for (let n=1;n<room;++n) for (const which of [0,1,2]) {
        data.fill(0x80);
        if (which === 0) data.fill(0,a+n*unit,a+(n+1)*unit);
        else data[b+n*unit+unit-1] = which === 1 ? 0 : 0xff;
        for (const budget of [1,2,7,55,56,57,58,59,70,120,400]) {
          randomState();
          regs[0] = unit === 1 ? 0x80n : 0x8080n;
          regs[1] = dataVA+BigInt(a+unit);
          regs[2] = dataVA+BigInt(b);
          const count = 7*n + (which === 0 ? 0 : 2);
          compare(Math.min(budget,count), Math.min(budget,count));
        }
      }
    }
    reset([1n,dataVA,dataVA+256n]);
    compare(2,2);
    reset([1n,dataVA,dataVA+256n]);
    mapData(dataVA,0);
    compare(1,0);
  }
});
test("noncanonical indirect targets fault before a push, jump or return commits", () => {
  for (const target of [0x800000000000n,0xffff7fffffffffffn]) {
    for (const text of ["ffd0","ffe0","ff11","ff21","c3","c21000","585bc3"]) {
      const pops=text==="585bc3"?2:0;
      load(hex(text));
      reset([target,sp,0n,77n,sp]);
      data.fill(0x44);
      view.setBigUint64(0x800+pops*8,target,true);
      const before=Buffer.from(data);
      compare(8,pops);
      assert.equal(regs[16],base+BigInt(pops));
      assert.equal(regs[4],sp+BigInt(pops*8));
      assert.equal(regs[STOP],18n);
      assert.deepEqual(data,before);
      if (pops) assert.equal(regs[3],0x4444444444444444n);
    }
  }
  for (const target of [0x7fffffffffffn,0xffff800000000000n]) {
    load(hex("ffd0"));
    reset([target,0n,0n,0n,sp]);
    compare(1,1);
    assert.equal(regs[16],target);
    assert.equal(regs[4],sp-8n);
  }
});
