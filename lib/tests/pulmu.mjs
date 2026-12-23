// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { once } from "node:events";
import test from "node:test";
import { Worker } from "node:worker_threads";
import { compilePulmu, pulmuPipeline } from "../pulmu/compile.js";
import { packPulmu, restorePulmu } from "../pulmu/cache.js";
import "./pulmu-fuzz.mjs";
import "./pulmu-cycles.mjs";
import "./pulmu-global.mjs";
import "./pulmu-images.mjs";
import { base, code, codePtr, compare, compile, compiler, cpu, fib, hex, oracle, regs, regsPtr, reset } from "./pulmu-harness.mjs";

const tiers = ["tier1", "tier2", "aot"];

test("BSWAP handles every register, preserves flags and zero-extends 32-bit results", () => {
  const values = Array(16).fill(0x80332211557799ffn);
  for (let r=0;r<16;++r) for (const wide of [false,true]) {
    const rex = 0x40 | (wide ? 8 : 0) | (r>>3);
    const fn = compile(Buffer.from([rex,0x0f,0xc8+(r&7)]));
    reset(values,0xad7n);
    compare(fn,1,1);
    assert.equal(regs[r],wide ? 0xff99775511223380n : 0xff997755n);
    assert.equal(regs[17],0xad7n);
  }
  const fn = compile(hex("48b8 0123456789abcdef 480fc8 490fcf 490fcf"));
  reset(values);
  compare(fn,4,4);
});

test("persistent modules validate build, tier, metadata, code and Wasm before execution", async () => {
  const product = compile(fib, 0, {tier:"tier2"});
  const source = fib.subarray(0, product.span);
  const request = {key:"test", rva:4096, tier:"tier2", bytes:fib};
  const saved = await packPulmu("build", request.key, request.rva, {...product,source});
  assert.ok(saved && !("source" in saved));
  const restore = (patch, record = saved, build = "build") => restorePulmu(build, {...request,...patch}, record);
  const hit = await restore({offset:1, bytes:Buffer.concat([hex("90"), fib])}, structuredClone(saved));
  assert.equal(hit.cache,"disk");
  const {f} = new WebAssembly.Instance(hit.module, {env:{memory:oracle.memory}}).exports;
  reset([0n,42n]);
  compare({run:budget => Number(f(regsPtr,cpu,codePtr,BigInt(budget),oracle.markEpoch(),oracle.stripes(),oracle.pairLock()))}, 200, 172);
  assert.equal(await restore({}, saved, "new build"), undefined);
  for (const patch of [{rva:4097},{tier:"tier1"},{key:"other"},{offset:1},{bytes:source.subarray(1)}])
    assert.equal(await restore(patch), undefined);
  for (const index of [0, source.length-1]) {
    const bytes = Buffer.from(source);
    bytes[index] ^= 1;
    assert.equal(await restore({bytes}), undefined);
  }
  const corrupt = structuredClone(saved);
  corrupt.wasm[corrupt.wasm.length-1] ^= 1;
  assert.equal(await restore({}, corrupt), undefined);
  for (const patch of [{prefix:-1},{span:0},{span:4097},{digest:new Uint8Array(32)},{foldedLoops:999},
    {opportunities:99},{entryCharge:999},{callEnd:1}])
    assert.equal(await restore({}, {...saved,...patch}), undefined);
  const invalid = await packPulmu("build", request.key, request.rva, {...product,source,wasm:hex("0061736d01000000")});
  assert.equal(await restore({},invalid), undefined);
  const layout = {length:4,delta:-512};
  const ordered = await packPulmu("build",request.key,request.rva,{...product,source,layout});
  assert.equal(await restore({},ordered),undefined);
  assert.equal((await restore({layout},ordered)).cache,"disk");
  for (const mismatch of [{length:3,delta:-512},{length:4,delta:42}]) {
    assert.equal(await restore({layout:mismatch},ordered),undefined);
    assert.equal(await restore({layout:mismatch},{...ordered,layout:mismatch}),undefined);
  }
});

test("tier hints restrict sampling to plausible work and account for the first block budget", () => {
  const straight = compile(hex("4889d0 4801c8 c3"),0,{tier:"tier1"});
  assert.equal(straight.opportunities,0);
  assert.equal(straight.callEnd,0);
  assert.equal(compile(hex("ff15 30100000")).callEnd,6);
  assert.equal(compile(hex("ffd2 90 ebfb"),3).callEnd,2);
  assert.equal(compile(hex("7402 ffd1 ffd2")).callEnd,0);
  assert.equal(straight.entryCharge,3);
  const input = hex("488b01 8b5104 cc");
  const first = compile(input,0,{tier:"tier1"});
  assert.ok(first.opportunities & 2);
  assert.equal(first.entryCharge,2);
  const advanced = compile(input,0,{tier:"tier2"});
  assert.equal(advanced.opportunities,0);
  assert.equal(advanced.improved,true);
});

test("tier selection, opt-in pass measurements and differential pass isolation", () => {
  assert.throws(() => pulmuPipeline("other"));
  assert.throws(() => pulmuPipeline("tier2", ["liveness"]));
  const ordinary = compile(fib);
  assert.equal(ordinary.metrics, undefined);
  for (const tier of tiers) {
    const full = compile(fib, 0, {tier, measure:true});
    const {timings, nodes, live, blocks, wasmBytes} = full.metrics;
    assert.ok(blocks >= 2 && live > 0 && live <= nodes);
    assert.equal(wasmBytes, full.wasm.length);
    for (const step of ["decode","lift","liveness","vectorize","loops","emit"])
      assert.ok(Number.isFinite(timings[step]) && timings[step] >= 0, step);
    const scalar = compile(fib, 0, {tier, disable:pulmuPipeline(tier), measure:true});
    assert.equal(scalar.foldedLoops, 0);
    assert.equal(scalar.metrics.timings.loops, undefined);
    for (const fn of [full,scalar]) {
      reset([0n, 42n]);
      compare(fn, 200, 172);
    }
  }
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
  const fn = compile(fib);
  assert.equal(fn.span, fib.length);
  assert.equal(fn.foldedLoops, 1);
  for (const n of [0, 1, 2, 5, 42, 93, 94, 200]) {
    for (let budget = 0; budget <= 4 * n + 8; ++budget) {
      reset([0n, BigInt(n)], 0x10ad7n);
      compare(fn, budget, Math.min(Math.floor(budget / 4) * 4, 4 + n * 4));
    }
  }
  reset([0n, 42n]);
  compare(fn, 200, 172);
  assert.equal(regs[0], 267914296n);
  assert.equal(regs[16], base + 20n);
});

test("a stale byte, pending interrupt, step or incompatible mode rejects an entry", () => {
  const fn = compile(fib);
  reset([0n, 12n]);
  for (let i = 0; i < fn.span; ++i) {
    code[i] ^= 1;
    assert.equal(fn.attempt(1000), -1);
    compare(fn, 1000, 0);
    code[i] ^= 1;
  }
  const irq = new Uint32Array(oracle.memory.buffer, Number(oracle.irq()), 1);
  irq[0] = 1;
  assert.equal(fn.attempt(1000), 0);
  compare(fn, 1000, 0);
  irq[0] = 0;
  regs[17] |= 0x100n;
  compare(fn, 1000, 0);
  reset();
  regs[regs.length - 4] = 1n;
  compare(fn, 1000, 0);
  reset();
  new DataView(oracle.memory.buffer, regs.byteOffset).setUint32(180, 1, true);
  compare(fn, 1000, 0);
  reset();
  regs[16] += 4096n - BigInt(fn.span) + 1n;
  compare(fn, 1000, 0);
});

test("live byte checks cover unaligned vectors, overlapping tails and the end of a page", () => {
  for (const n of [...Array.from({length:65}, (_,i)=>i+1), 255, 4096]) {
    const bytes = Buffer.alloc(n,0x90);
    const fn = compile(bytes);
    const offset = code.length - n;
    code.set(bytes,offset);
    if (offset) code[offset-1] = 0xcc;
    reset();
    regs[16] += BigInt(offset);
    const invoke = () => fn.f(regsPtr,cpu,codePtr+BigInt(offset),BigInt(n),oracle.markEpoch(),oracle.stripes(),oracle.pairLock());
    const before = regs.slice();
    for (let i=offset; i<code.length; ++i) {
      code[i] ^= 0x40;
      assert.equal(invoke(),-1n);
      code[i] ^= 0x40;
    }
    assert.deepEqual(regs.slice(),before);
    assert.equal(invoke(),BigInt(n));
    assert.equal(regs[16],base+4096n);
  }
});

test("invalid, truncated, privileged or unsupported instructions remain at RIP", () => {
  for (const text of ["", "48", "488b", "0f", "0f05", "0f0b", "cc", "f001c0", "f390", "eb", "e801", "c5f857c0"]) {
    assert.equal(compilePulmu(compiler, hex(text)), null, text);
  }
  const fn = compile(hex("b801000000 83c002 0f05 31c0"));
  reset();
  compare(fn, 100, 2);
  assert.equal(regs[0], 3n);
  assert.equal(regs[16], base + 8n);
});

test("an interior entry follows a backward edge and guards the reachable prefix", () => {
  const bytes = hex("cc 4801d0 ffc9 75f9 cc");
  for (const bad of [-1, 0, 0.5, 8, 9, 2**32])
    assert.equal(compilePulmu(compiler, bytes, bad), null);
  const fn = compile(bytes, 4);
  assert.equal(fn.prefix, 3);
  assert.equal(fn.span, 7);
  for (let budget = 0; budget <= 80; ++budget) {
    reset([1n, 25n, 3n]);
    regs[16] += 4n;
    compare(fn, budget, budget >= 74 ? 74 : undefined);
  }
  reset([1n, 25n, 3n]);
  regs[16] += 4n;
  for (let i = 1; i < 8; ++i) {
    code[i] ^= 1;
    assert.equal(fn.attempt(80), -1);
    code[i] ^= 1;
  }
  regs[16] = base + 2n; // prefix crosses a page
  compare(fn, 80, 0);
  regs[16] = base + 4093n; // suffix crosses a page
  compare(fn, 80, 0);
  regs[16] = base + 4n;
  code[0] ^= 1;
  compare(fn, 80, 74);
  assert.equal(regs[0], 73n);
  assert.equal(regs[16], base + 8n);
});

test("a backward jump keeps RIP-relative operands, return addresses and fault PCs", () => {
  const fn = compile(hex("cc 488d0508000000 e8f4ffffff ebf2"), 13);
  reset([0n,0n,0n,0n,sp]);
  regs[16] += 13n;
  oracle.flush(dataVA);
  compare(fn, 10, 2, data);
  assert.equal(regs[16], base + 8n);
  reset([0n,0n,0n,0n,sp]);
  regs[16] += 13n;
  prime();
  compare(fn, 10, 3, data);
  assert.equal(regs[0], base + 16n);
  assert.equal(regs[16], base + 1n);
  assert.equal(view.getBigUint64(0x7f8, true), base + 13n);
  const unsupported = compile(hex("cc ffc0 ebfb"), 1);
  assert.equal(unsupported.prefix, 0);
  reset();
  regs[16] += 1n;
  compare(unsupported, 10, 2);
  assert.equal(regs[16], base);
});

test("block arguments across diamonds, loops with multiple blocks and cross-edges", () => {
  for (const [text, count] of [
    ["85c9 7405 4801d0 eb03 4829d0 48ffc0 cc", null],
    ["85c9 740b ffc9 7407 488d440801 ebf1 cc", null],
    ["eb02 0f0b 31c0 83c008 cc", 3],
    ["48ffc0 4889c1 4889d0 4889ca 4892 488d0512345678 cc", 6],
    ["90".repeat(160) + "cc", 160],
  ]) {
    const fn = compile(hex(text));
    for (let i = 0; i < 128; i++) {
      randomState();
      regs[1] = BigInt(i % 7);
      assert.ok(compare(fn, 200, count ?? undefined) > 0);
      if (count === null) assert.equal(regs[16], base + BigInt(fn.span));
    }
  }
});

test("all branch predicates, setcc, cmovcc and signed/unsigned widths", () => {
  for (let cc = 0; cc < 16; ++cc) {
    const fn = compile(Buffer.from([0x0f, 0x40 + cc, 0xc1, 0x0f, 0x90 + cc, 0xc6,
      0x0f, 0x80 + cc, 3, 0, 0, 0, 0x48, 0xff, 0xc2, 0xcc]));
    for (let mask = 0; mask < 32; ++mask) {
      randomState();
      regs[17] = 0x202n | [1n, 4n, 64n, 128n, 2048n].reduce((v, flag, i) =>
        v | (mask & (1 << i) ? flag : 0n), 0n);
      const n = compare(fn, 4);
      assert.ok(n === 3 || n === 4);
    }
  }
  for (const text of ["86e0", "4086e0", "6691", "4190", "4863c2", "0fb6fc", "480fbec0",
    "66450fbfc2", "4d0fb7fc", "6689c2", "674f8d5cfc80", "4c8d1d78563412"]) {
    const fn = compile(hex(text));
    for (let i = 0; i < 32; ++i) {
      randomState();
      compare(fn, 1, 1);
    }
  }
});

test("a fused CMP preserves all flags and the signed or unsigned order at every width", () => {
  for (const [width,cmp] of [[8,"38cc"],[16,"6639c8"],[32,"39c8"],[64,"4839c8"]]) {
    const sign = 1n << BigInt(width - 1);
    const limits = [0n,1n,sign-1n,sign,sign+1n,2n*sign-1n];
    for (const cc of [2,3,6,7,12,13,14,15]) {
      for (const op of [[0x0f,0x90+cc,0xc2],[0x48,0x0f,0x40+cc,0xda]]) {
        const fn = compile(Buffer.concat([hex(cmp),Buffer.from(op)]));
        for (const x of limits) for (const y of limits) {
          reset([width === 8 ? x<<8n : x,y,31n,44n],0x10ad7n);
          compare(fn,2,2);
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
      const fn = compile(Buffer.from([...prefix, op + (byte ? 0 : 1), 0xc8]));
      for (const a of limits) for (const b of limits) for (const cf of [0n, 1n]) {
        reset([a, b], 0xad6n | cf);
        regs[8] = a;
        compare(fn, 1, 1);
      }
    }
  }
});

test("shifts and rotates include masked counts, through-carry, AH and 32-bit zero extension", () => {
  for (const [prefix,op,rm] of [["",0xd2,0],["",0xd2,4],["66",0xd3,0],["",0xd3,0],["48",0xd3,0]]) {
    for (let mode = 0; mode < 8; ++mode) {
      const fn = compile(Buffer.concat([hex(prefix),Buffer.from([op, 0xc0 | (mode << 3) | rm])]));
      for (let count = 0; count < 256; ++count) for (const cf of [0n,1n]) {
        randomState();
        regs[1] = BigInt(count);
        regs[17] = (regs[17] & ~1n) | cf;
        compare(fn, 1, 1);
      }
    }
  }
  for (const text of ["d0c4", "66d1d8", "c0e017", "c1f91f", "49c1ca3f", "48d1f8", "c1e020", "48d3e1"]) {
    const fn = compile(hex(text));
    for (let i = 0; i < 64; ++i) {
      randomState();
      compare(fn, 1, 1);
    }
  }
});

test("multiply checks full precision and preserves unaffected flags", () => {
  const edges = [0n,1n,-1n,2n,-2n,0x7fffn,0x8000n,0x7fffffffn,-0x80000000n,0xffffffffn,
    1n << 32n, -1n << 32n, (1n<<63n)-1n, 1n<<63n];
  for (const text of ["660fafc1","0fafc1","480fafc1","666bc1fe","6669c10080",
    "6bc17f","486bc180","4869c1ffffffff","4869c100000080","480fafc0",
    "f6e1","f6e4","f6e9","66f7e1","66f7e9","f7e1","f7e9","48f7e1","48f7e9","48f7e2","48f7e8"]) {
    const fn = compile(hex(text));
    for (const a of edges) for (const b of edges) {
      reset([a,b,b],0xad7n);
      compare(fn,1,1);
    }
    for (let i = 0; i < 1024; ++i) {
      randomState();
      if (i & 1) regs[1] = BigInt.asIntN(i % 64 + 1, regs[1]);
      compare(fn,1,1);
    }
  }
  for (const text of ["6698","98","4898","6699","99","4899"]) {
    const fn = compile(hex(text));
    for (const a of edges) {
      reset([a,0n,-1n]);
      compare(fn,1,1);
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
    const fn = compile(Buffer.from(bytes));
    for (let round = 0; round < 16; ++round) {
      randomState();
      compare(fn, count, count);
    }
  }
});

const dataVA = 0x71000000n;
const data = new Uint8Array(oracle.memory.buffer, Number(oracle.page(dataVA, 6)), 4096);
const view = new DataView(data.buffer, data.byteOffset, data.length);
const sp = dataVA + 0x800n;
const destination = 0x140003000n;
function prime() {
  assert.equal(oracle.probe(dataVA, 0), 1);
  assert.equal(oracle.probe(dataVA, 1), 1);
}

for (const tier of tiers) test(tier + " NUL scans preserve every byte/word exit, offset, flag and budget boundary", () => {
  for (const [unit, text, mask] of [
    [1,"807c010100 488d4001 75f5","fd23fd64"],
    [2,"66837c010200 488d4002 75f4","fd2dfd8401"],
  ]) {
    const fn = compile(hex(text), 0, {tier});
    assert.ok(Buffer.from(fn.wasm).includes(hex(mask)), "expected a vector NUL test");
    for (const start of [0,1,7,15,4058,4080,4081,4094]) {
      const room = Math.floor((4096-start)/unit);
      for (let n = 0; n <= Math.min(room,48); ++n) {
        data.fill(0x80);
        data.fill(0,start+unit*n,start+unit*(n+1));
        if (unit === 2 && n) data[start+unit*(n-1)] = 0; // nonzero high byte
        for (const budget of [2,3,23,24,25,47,48,49,96,191]) {
          randomState();
          regs[0] = -BigInt(unit);
          regs[1] = dataVA + BigInt(start);
          prime();
          compare(fn,budget,3*Math.min(Math.floor(budget/3),n+1,room));
        }
      }
    }
    reset([-BigInt(unit),dataVA]);
    oracle.flush(dataVA);
    compare(fn,100,0);
    reset([-BigInt(unit),0x800000000000n]);
    compare(fn,100,0);
  }
});

test("scans reject scaled, aliased, segmented or different comparisons and strides", () => {
  for (const text of [
    "807c410100 488d4001 75f5", "807c000100 488d4001 75f5",
    "65807c010100 488d4001 75f4", "807c010101 488d4001 75f5",
    "807c010100 488d4002 75f5", "807c010100 488d5001 75f5",
    "807c010100 488d4001 74f5", "807c010100 8d4001 75f6",
  ]) assert.ok(!Buffer.from(compile(hex(text)).wasm).includes(hex("fd23fd64")),text);
});

const findByte = "0fbe10 39d1 740a 4883c001 84d2 75f1";
const findWord = "0fb708 6639d1 740b 4883c002 6685c9 75ef";
const lastByte = "440fbe01 4439c2 480f44c1 4883c101 4585c0 75ec";
const lastWord = "440fb701 664139d0 480f44c1 4883c102 664585c0 75ea";

for (const tier of tiers) test(tier+" first and last character searches preserve misses, matches and the full register state", () => {
  for (const [text,unit,last,needle] of [[findByte,1,false,1],[findWord,2,false,2],[lastByte,1,true,2],[lastWord,2,true,2]]) {
    const fn = compile(hex(text),0,{tier,measure:true});
    assert.equal(fn.metrics.scans,1);
    assert.ok(Buffer.from(fn.wasm).includes(hex(unit === 1 ? "fd0ffd23" : "fd10fd2d")));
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
            prime();
            const hit = value === target && pos < n;
            const stops = !last && (hit || (value === 0n && n < room));
            const count = stops ? (hit ? pos : n)*6+3 : Math.min(n+1,room)*6;
            compare(fn,budget,budget >= count ? count : undefined);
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
    oracle.flush(dataVA);
    compare(fn,300,0);
  }
});

test("character search skips no aliased, truncated, conditional-write or high-byte variants", () => {
  for (const [text,from,to] of [
    [findByte,"39d1","39d0"],[findByte,"39d1","39d2"],[findByte,"39d1","38e2"],
    [findByte,"740a","750a"],[findByte,"84d2","84f6"],[findByte,"75f1","75f2"],
    [findWord,"4883c002","4883c001"],[findWord,"6685c9","6685d1"],
    [lastByte,"480f44c1","480f45c1"],[lastByte,"480f44c1","480f44d1"],
    [lastByte,"480f44c1","480f44c9"],[lastWord,"440fb701","440fb700"],
  ]) assert.equal(compile(hex(text.replace(from,to)),0,{measure:true}).metrics.scans,0,from+" -> "+to);
});

const memchr = "381f 740c 4883c701 4883c6ff 75f2";
const strnlen = "803800 740d 4883c001 4883c7ff 75f1";
const wcsnlen = "66833c4700 7410 4883c001 4839c6 75f0";

for (const tier of tiers) test(tier+" counted SIMD searches preserve exact pointer, count and page boundaries", () => {
  for (const text of [memchr,strnlen,wcsnlen]) {
    const fn = compile(hex(text),0,{tier,measure:true});
    assert.equal(fn.metrics.scans,1);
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
            prime();
            const count = pos < Math.min(limit,room) ? pos*5+2 : Math.min(limit,room)*5;
            compare(fn,budget,budget>=count ? count : undefined);
          }
        }
      }
    }
  }
});

test("counted SIMD searches reject changing needles, aliased counters and incorrect index scales", () => {
  for (const [text,from,to] of [
    [memchr,"381f","383f"],[memchr,"381f","3827"],[memchr,"4883c6ff","4883c7ff"],
    [memchr,"740c","750c"],[strnlen,"4883c7ff","4883c7fe"],[strnlen,"803800","803801"],
    [wcsnlen,"4700","0700"],[wcsnlen,"4700","4000"],[wcsnlen,"4839c6","4839c0"],
  ]) assert.equal(compile(hex(text.replace(from,to)),0,{measure:true}).metrics.scans,0,from+" -> "+to);
});

const boundedScan = "0fb60c07 380c03 720f 7714 4883c001 4839c6 75ec";
const bytePair = "3a02 7511 4883c201 0fb601 4883c101 84c0 75ed";
const wordPair = "663b02 7512 4883c202 0fb701 4883c102 6685c0 75eb";

for (const tier of tiers) test(tier + " bounded comparisons stop on the first unequal unsigned byte or the exact count", () => {
  const fn = compile(hex(boundedScan), 0, {tier});
  assert.ok(Buffer.from(fn.wasm).includes(hex("fd24fd64")));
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
        prime();
        const count = 7*n - (mismatch && a!==b ? 5-mismatch : 0);
        compare(fn,budget,budget>=count ? count : undefined);
      }
    }
  }
  // First and second probes can fail independently at the next page.
  for (const [a,b,completed] of [[4085,1,0],[0,4085,1]]) {
    data.fill(42);
    reset([0n,0n,0n,dataVA+BigInt(b),0n,0n,12n,dataVA+BigInt(a)]);
    prime();
    compare(fn,1000,77+completed);
  }
});

for (const tier of tiers) test(tier + " string comparisons check both windows, keep the live first value and stop at NUL", () => {
  for (const [unit,text,mask] of [[1,bytePair,"fd24"],[2,wordPair,"fd2e"]]) {
    const fn = compile(hex(text), 0, {tier});
    assert.ok(Buffer.from(fn.wasm).includes(hex(mask)));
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
          prime();
          const count = 7*n + (which === 0 ? 0 : 2);
          compare(fn,budget,budget>=count ? count : undefined);
        }
      }
    }
    reset([1n,dataVA,dataVA+256n]);
    prime();
    compare(fn,400,2);
    oracle.flush(dataVA);
    compare(fn,400,0);
  }
});

test("comparison scans reject aliases, high-byte operands, changed conditions and scaled addresses", () => {
  for (const [source,from,to] of [
    [bytePair,"3a02","3a22"], [bytePair,"4883c201","4883c101"], [bytePair,"0fb601","0fb602"],
    [bytePair,"84c0","84e4"], [bytePair,"7511","7411"], [bytePair,"75ed","74ed"],
    [boundedScan,"0fb60c07","0fb60c47"], [boundedScan,"380c03","380c01"],
    [boundedScan,"720f","730f"], [boundedScan,"7714","7614"], [boundedScan,"4839c6","4839c1"],
  ]) assert.ok(!Buffer.from(compile(hex(source.replace(from,to))).wasm).includes(hex("fd5d0000")), from+" -> "+to);
});

const vectors = new BigUint64Array(regs.buffer,regs.byteOffset + oracle.ymmOffset(),16*4);
function vectorState() {
  randomState();
  for (let i=0; i<vectors.length; ++i)
    vectors[i] = BigInt(random()) << 32n | BigInt(random());
}

test("MOVMSK and PMOVMSKB preserve XMM inputs and pack lane sign bits into a zero-extended GPR", () => {
  for (const [text,width] of [["450f50df",32],["66450f50df",64],["66450fd7df",8]]) {
    const fn = compile(hex(text)); // r11d, xmm15
    for (let lane=0;lane<128/width;++lane) {
      vectorState();
      const bit = width*(lane+1)-1;
      vectors[60] = vectors[61] = 0n;
      vectors[60+(bit>>6)] = 1n << BigInt(bit & 63);
      compare(fn,1,1);
      assert.equal(regs[11],1n << BigInt(lane));
    }
  }
  const fn = compile(hex("660fefc0 660fd7c0 660f50c8 0f50d0"));
  vectorState();
  compare(fn,4,4);
});

test("PREFETCH hints never turn inaccessible or noncanonical addresses into faults", () => {
  for (const opcode of ["0f1801","0f1809","0f1811","0f1819","0f0d09","410f184b08"]) {
    const fn = compile(hex("48ffc0 "+opcode+" 4811d0"));
    for (const address of [0n,1n << 48n,-1n]) {
      randomState();
      regs[1] = regs[11] = address;
      compare(fn,3,3);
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
    const fn = compile(hex(text));
    for (let i=0;i<32;++i) {
      vectorState();
      compare(fn,1,1);
    }
  }
});

test("XMM memory transfers validate all bytes and keep exact state on a side exit", () => {
  prime();
  for (const [text, count, aligned] of [
    ["0f1001 0f114110",2,false], ["f30f6f01 f30f7f4110",2,false],
    ["f30f1001 f30f114110",2,false], ["f20f1001 f20f114110",2,false],
    ["f30f7e01 660fd64110",2,false], ["66480f6e01 66480f7e4110",2,false],
    ["0f2801 0f294110",2,true], ["660f2801 660f294110",2,true],
    ["660f6f01 660f7f4110",2,true], ["660fef01 660fdb4110 0f574120",3,true],
    ["660fefc0 0f1101 0f280a",2,false],
  ]) {
    const fn = compile(hex(text));
    for (let i=0;i<32;++i) {
      vectorState();
      for (let j=0;j<64;++j) data[j] = random() >>> 24;
      regs[1] = dataVA + BigInt(aligned ? 0 : i%16);
      regs[2] = 0x33333000n;
      compare(fn,20,count,data);
    }
  }
  for (const text of ["0f2801","0f2901","660f6f01","660f7f01","660fef01"]) {
    const fn = compile(hex(text));
    vectorState();
    regs[1] = dataVA+1n;
    compare(fn,1,0,data);
  }
  const split = compile(hex("0f1101"));
  vectorState();
  regs[1] = dataVA+4081n;
  compare(split,1,0,data);
});

test("aligned XMM access respects the interpreter's stripe, including sequence wrap", () => {
  prime();
  const at = Number(oracle.stripes()) + ((data.byteOffset >> 4) & 63)*64;
  const seq = new Uint32Array(data.buffer, at, 1);
  for (const text of ["0f2801","660f7f01"]) {
    const fn = compile(hex("ff c0 "+text));
    vectorState();
    regs[1] = dataVA;
    Atomics.store(seq,0,1);
    try {
      compare(fn,4,1,data);
      assert.equal(regs[16],base+2n);
      assert.equal(Atomics.load(seq,0),1);
    } finally {
      Atomics.store(seq,0,0);
    }
  }
  const fn = compile(hex("660f7f01"));
  vectorState();
  regs[1] = dataVA;
  Atomics.store(seq,0,0xfffffffe);
  assert.equal(fn.run(1),1);
  assert.equal(Atomics.load(seq,0),0);
  assert.equal(view.getBigUint64(0,true),vectors[0]);
  assert.equal(view.getBigUint64(8,true),vectors[1]);
});

test("two workers never observe a torn aligned XMM transfer", async () => {
  prime();
  reset([0n,dataVA]);
  const store = hex("660f7f01");
  const module = new WebAssembly.Module(compile(store).wasm);
  const reader = compile(hex("660f6f01"));
  code.set(store,64);
  const writerRegs = new BigUint64Array(data.buffer,data.byteOffset+512,regs.length);
  writerRegs.set(regs);
  const stop = new Int32Array(new SharedArrayBuffer(4));
  const writer = new Worker(new URL("./pulmu-writer.mjs",import.meta.url), {workerData:{
    module, memory:oracle.memory, regsPtr:BigInt(writerRegs.byteOffset), ymmOffset:oracle.ymmOffset(),
    cpu, codePtr:codePtr+64n, pc:base+64n, epoch:oracle.markEpoch(), stripes:oracle.stripes(), pair:oracle.pairLock(), stop,
  }});
  try {
    await once(writer,"message");
    for (let i=0;i<100000;++i) {
      regs[16] = base;
      const n = reader.attempt(1);
      if (!n) continue; // contention hands back at the original RIP
      assert.equal(n,1);
      assert.equal(vectors[0] ^ vectors[1],0xffffffffffffffffn);
    }
  } finally {
    const exit = once(writer,"exit");
    Atomics.store(stop,0,1);
    assert.deepEqual(await exit,[0]);
  }
  regs[16] = base;
  assert.equal(reader.run(1),1);
  assert.equal(vectors[0] ^ vectors[1],0xffffffffffffffffn);
});

test("context capture merges live arithmetic flags, MXCSR and read-only segment selectors", () => {
  prime();
  const fn = compile(hex("9c c74130 0f001000 0fae5934 8c4938 8c593a 8c413c 8c613e 8c6940 8c5142 8f4144"));
  for (const flags of [0x202n,0x204ed7n,0x3108d7n]) {
    reset([],flags);
    regs[1] = dataVA;
    regs[4] = sp;
    data.fill(0xcc);
    compare(fn,10,10,data);
    assert.equal(regs[4],sp);
    assert.equal(view.getBigUint64(0x44,true),(flags & 0x247fd5n) | 2n);
  }
  for (const [bytes,count] of [
    ["4801d0 9c 59",3],["29d0 669c 6659",3],["31c9 9c 488f0424",3],
    ["ffc9 66489c 66418f00",3],["8cc0 668cc9 4d8ce3 418cd6 8cd8 8cea",6],
    ["9c 8f442410",2],["669c 668f442402",2],["9c 8fc4",2],
  ]) {
    const fn = compile(hex(bytes));
    for (let i=0;i<32;++i) {
      randomState();
      regs[4] = sp;
      regs[8] = dataVA+512n;
      compare(fn,32,count,data);
    }
  }
});

test("a failed POP store recovers the original RSP and committed PUSHF bytes", () => {
  prime();
  const fn = compile(hex("4801d0 9c 8f01"));
  for (const bad of [0n,dataVA+4092n,base,1n<<48n]) {
    randomState();
    regs[1] = bad;
    regs[4] = sp;
    compare(fn,3,2,data);
    assert.equal(regs[4],sp-8n);
    assert.equal(regs[16],base+4n);
  }
  const failed = compile(hex("9c"));
  reset();
  regs[4] = dataVA+1n;
  compare(failed,1,0,data);
});

test("full functions return through the guest stack, with exact RSP and RIP", () => {
  prime();
  for (const [bytes, count] of [
    [fib, 173],
    [hex("55 4889e5 4883ec20 48894df8 488b45f8 4883c420 5d c3"), 8],
    [hex("4150 6aff 5b 4158 68fefefefe 58 c21000"), 7],
    [hex("6651 665a c3"), 3],
  ]) {
    const fn = compile(bytes);
    randomState();
    regs[1] = 42n;
    regs[4] = sp;
    view.setBigUint64(0x800, destination, true);
    compare(fn, 1000, count, data);
    assert.equal(regs[16], destination);
    assert.equal(regs[4], sp + (bytes.at(-1) === 0xc3 ? 8n : 24n));
  }
});

test("near calls check the target and preserve the caller's stack ordering", () => {
  prime();
  for (const [text, count, target] of [
    ["e800000000",1,base+5n], ["e8fbffffff",1,base],
    ["66e805000000",1,base+11n], ["4889c1 ffd1",2,destination],
    ["ffd4",1,sp], ["ff5424f8",1,destination], ["66ff10",1,destination],
    ["ff7424f8 58 ffd0",3,destination],
  ]) {
    const bytes = hex(text), fn = compile(bytes);
    reset([text === "66ff10" ? sp-8n : destination,0n,0n,0n,sp],0x10ad7n);
    view.setBigUint64(0x7f8,destination,true);
    compare(fn, 100, count, data);
    assert.equal(regs[16],target,text);
    assert.equal(regs[4],sp-8n,text);
    assert.equal(view.getBigUint64(0x7f8,true),base+BigInt(bytes.length),text);
  }
  for (const [text, target, rsp] of [
    ["ffd0",0x800000000000n,sp],
    ["ff10",dataVA+4094n,sp],
    ["e801000000",destination,dataVA+4n],
  ]) {
    const fn = compile(hex("ff c1 " + text));
    reset([target,1n,0n,0n,rsp]);
    compare(fn,100,1,data);
    assert.equal(regs[4],rsp);
    assert.equal(regs[16],base+2n);
  }
});

test("tail branches and escaping conditional edges retain fallthrough and exact faults", () => {
  prime();
  for (const [text,target] of [["ebfc",base-2n],["e90b100000",base+0x1010n],
    ["ffe0",destination],["ff2424",destination]]) {
    const fn = compile(hex(text));
    reset([destination,0n,0n,0n,sp]);
    view.setBigUint64(0x800,destination,true);
    compare(fn,10,1,data);
    assert.equal(regs[16],target);
  }
  for (const text of ["85c0 75f8 ffc0", "85c0 0f8500100000 ffc0"]) {
    const fn = compile(hex(text));
    for (const v of [0n,1n]) {
      reset([v]);
      compare(fn,100,v ? 2 : 3);
    }
  }
  const fn = compile(hex("750f 90"));
  reset();
  regs[16] = 0x7ffffffffff0n;
  compare(fn,100,0);
  regs[17] |= 0x40n;
  assert.equal(fn.run(100),2);
  assert.equal(regs[16],0x7ffffffffff3n);
});

test("ordered loads, stores, partial writes, RMW, FS/GS and indexed addresses", () => {
  prime();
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
    const fn = compile(hex(text));
    for (let i = 0; i < 64; ++i) {
      randomState();
      regs[1] = dataVA + 128n + BigInt(i);
      regs[2] = 5n;
      regs[19] = 0x100n;
      regs[20] = 0x200n;
      for (let j = 0; j < 256; j++) data[128 + j] = random() >>> 24;
      compare(fn, count, count, data);
    }
  }
});

test("locked arithmetic, implicit exchanges and compare-exchange use actual old values and flags", () => {
  prime();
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
      const fn = compile(hex(instruction));
      for (let i=0;i<48;++i) {
        randomState();
        regs[1] = dataVA;
        if (i%4 === 0) regs[2] = 0xffffffffffffffffn;
        view.setBigUint64(0,[regs[0],regs[2],0n,1n,0xffffffffffffffffn,regs[7]][i%6],true);
        compare(fn,1,1,data);
        assert.equal(new Uint32Array(data.buffer,Number(oracle.pairLock()),1)[0],0);
      }
    }
  }
  // Invalid forms and unsupported operators must not silently become a
  // load/store pair.
  for (const text of ["f001c0","f08901","f0ff11","f0f719","f00fba2901","f0f348830901"])
    assert.equal(compilePulmu(compiler,hex(text)),null,text);
});

test("concurrent LOCK XADD gives each worker a unique previous value", async () => {
  prime();
  reset([0n,dataVA]);
  const module = new WebAssembly.Module(compile(hex("f0 48 0f c1 11")).wasm);
  view.setBigUint64(0,0n,true);
  const seen = new Uint8Array(new SharedArrayBuffer(100000));
  const start = new Int32Array(new SharedArrayBuffer(4));
  const workers = [0,1].map(i => {
    const state = new BigUint64Array(data.buffer,data.byteOffset+512+i*regs.byteLength,regs.length);
    state.set(regs);
    return new Worker(new URL("./pulmu-rmw-worker.mjs",import.meta.url),{workerData:{
      module,memory:oracle.memory,
      regsPtr:BigInt(state.byteOffset),cpu,codePtr,pc:base,
      epoch:oracle.markEpoch(),stripes:oracle.stripes(),pair:oracle.pairLock(),seen,start,
    }});
  });
  try {
    await Promise.all(workers.map(w => once(w,"message")));
    const exits = Promise.all(workers.map(w => once(w,"exit")));
    Atomics.store(start,0,1);
    Atomics.notify(start,0);
    assert.deepEqual(await exits,[[0],[0]]);
    assert.ok(seen.every(count => count === 1));
    assert.equal(view.getBigUint64(0,true),BigInt(seen.length));
  } finally {
    await Promise.all(workers.map(w => w.terminate()));
  }
});

test("a busy pair lock or unaligned operand hands back before the RMW without losing the prefix", () => {
  prime();
  const pair = new Uint32Array(data.buffer,Number(oracle.pairLock()),1);
  const fn = compile(hex("ff c0 f0 48 83 29 01 48 8b 12"));
  for (const offset of [0n,1n,4093n]) {
    view.setBigUint64(0,42n,true);
    reset([0n,dataVA+offset,0x33333000n]);
    if (!offset) Atomics.store(pair,0,1);
    try {
      compare(fn,4,1,data);
      assert.equal(regs[16],base+2n);
      assert.equal(Atomics.load(pair,0),offset ? 0 : 1);
    } finally {
      Atomics.store(pair,0,0);
    }
  }
  reset([0n,dataVA,0x33333000n]);
  compare(fn,4,2,data);
  assert.equal(regs[16],base+7n);
  assert.equal(view.getBigUint64(0,true),41n);
  assert.equal(Atomics.load(pair,0),0);
});

test("a failed access commits the prefix once, resumes before the faulting op", () => {
  prime();
  const missing = 0x33333000n;
  const fn = compile(hex("48ff01 4801d0 488b1a 48ff01"));
  view.setBigUint64(0, 5n, true);
  reset([0xffffffffffffffffn, dataVA, missing]);
  compare(fn, 100, 2, data);
  assert.equal(regs[16], base + 6n);
  assert.equal(view.getBigUint64(0, true), 6n);
  assert.equal(oracle.interpret(1), 0);
  assert.equal(oracle.fault(), missing);
  assert.equal(view.getBigUint64(0, true), 6n);
});

test("TLB checks can be shared within a block without caching guest data or widening access", () => {
  prime();
  // Keep the same register inputs, changing only the last address.
  const distinct = compile(hex("488b01 48891a 4801f8 488b37")).wasm.length;
  const fn = compile(hex("488b01 48891a 4801f8 488b31"));
  assert.ok(fn.wasm.length < distinct, "a repeated read should reuse the translated pointer");
  view.setBigUint64(0,12n,true);
  reset([0n,dataVA,dataVA,43n,sp,0n,0n,1n]);
  compare(fn,4,4,data);
  assert.equal(regs[0],13n);
  assert.equal(regs[6],43n);
  // A one-byte read proves neither the full width nor the right to write.
  const wide = compile(hex("8a01 488b19"));
  reset([0n,dataVA+4095n]);
  compare(wide,2,1,data);
  const ro = 0x42001000n;
  oracle.page(ro,2);
  assert.equal(oracle.probe(ro,0),1);
  const write = compile(hex("488b01 8801"));
  reset([0n,ro]);
  compare(write,2,1);
});

test("a cold side exit recovers dead flags from the original load after an aliasing store", () => {
  prime();
  // mov rax,[rcx] / imul rax,rbx / mov [rcx],rdi / mov r9,[rdx] / xor eax,eax
  const fn = compile(hex("488b01 480fafc3 488939 4c8b0a 31c0"));
  for (let i = 0; i < 128; ++i) {
    randomState();
    regs[1] = dataVA;
    regs[2] = i & 1 ? dataVA : 0x33333000n;
    regs[3] = 3n;
    const operand = i & 2 ? 1n : 1n << 62n;
    regs[7] = operand === 1n ? 1n << 62n : 1n;
    view.setBigUint64(0,operand,true);
    compare(fn,100,i & 1 ? 5 : 3,data);
    if (!(i & 1)) {
      assert.equal(regs[0],operand * 3n);
      assert.equal(regs[17] & 0x801n,operand === 1n ? 0n : 0x801n);
    }
  }
});

test("cold TLB, page straddles, read-only stores and noncanonical addresses hand back", () => {
  const ro = 0x42000000n;
  oracle.page(ro, 2);
  assert.equal(oracle.probe(ro, 0), 1);
  const load = compile(hex("488b01"));
  reset([444n, dataVA], 0x10202n);
  oracle.flush(dataVA);
  compare(load, 1, 0);
  prime();
  compare(load, 1, 1);
  for (const p of [dataVA + 4093n, 0x800000000000n, 0xffffffffffffffffn]) {
    reset([0n, p]);
    compare(load, 1, 0);
  }
  reset([0n, dataVA + 1n], 0x40202n);
  compare(load, 1, 0);
  const store = compile(hex("48ffc0 488901"));
  reset([123n, ro]);
  compare(store, 2, 1);
  assert.equal(oracle.interpret(1), 0);
  assert.equal(oracle.fault(), ro);
  // CMPXCHG requires write access on both outcomes, even with a hot read translation.
  for (const text of ["f0 48 0f b1 11","f0 48 83 29 01","48 87 11"]) {
    const rmw = compile(hex(text));
    reset([123n,ro,5n]);
    compare(rmw,1,0);
    assert.equal(oracle.interpret(1),0);
    assert.equal(oracle.fault(),ro);
  }
  const ret = compile(hex("31c0 c3"));
  view.setBigUint64(0x800, 1n << 47n, true);
  reset([123n, 0n, 0n, 0n, sp]);
  compare(ret, 2, 1, data);
  assert.equal(regs[4], sp);
  assert.equal(regs[16], base + 2n);
});

// Two-instruction blocks, each with a fallthrough and a short conditional
// edge. This exercises nested loops, jumps into the middle of loops and
// crossing cycles. Compare all registers and flags at the actual side exit.
test("structured and dispatch-loop control flow agree with the AMD64 interpreter", () => {
  let word = 0x409586fc;
  function byte() {
    word = (Math.imul(word, 1664525) + 1013904223) >>> 0;
    return word >>> 24;
  }
  function check(targets) {
    const bytes = [];
    for (const [i,target] of targets.entries()) {
      const op = [0xc0,0xe8,0xf0,0xf8][byte() & 3]; // add, sub, xor or cmp
      bytes.push(0x83,op | (byte() & 7),byte(),0x70 | (byte() & 15),(target-i-1)*5);
    }
    for (const offset of [0, 5 * (targets.length - 1)]) {
      const fn = compile(Buffer.from([...bytes,0xcc]), offset);
      for (const budget of [2,11,62,63,64,65,128,331]) {
        reset(Array.from({length:16}, () => BigInt(byte() - 128)),0x10ad7n);
        regs[16] += BigInt(offset);
        assert.ok(compare(fn,budget) > 0);
      }
    }
  }
  check([6,4,2,1,0,6]); // nested and self loops with exits
  check([2,1,1]); // two entries to the same cycle
  check([1,2,0,1]); // crossed back edges
  for (let i=0; i<128; ++i) {
    const n = 3 + (byte() % 22);
    check(Array.from({length:n}, () => byte() % (n+1)));
  }
});

// Feed a test page to the generated mark-epoch load. The first guest
// instruction increments it. This makes the poll observable at an exact
// point without a racing host timer or changes to the interpreter.
test("polls bound every forward path and precede a batched loop", () => {
  const epoch = new BigUint64Array(oracle.memory.buffer,Number(oracle.markEpoch()),1);
  function verify(bytes,edx,expected) {
    const fn = compile(hex("48ff01 "+bytes)); // inc qword ptr [rcx]
    reset([1n,dataVA,BigInt(edx)]);
    prime();
    view.setBigUint64(0,epoch[0],true);
    const run = n => Number(fn.f(regsPtr,cpu,codePtr,BigInt(n),BigInt(data.byteOffset),oracle.stripes(),oracle.pairLock()));
    compare({run},300,expected,data);
  }
  // Each jump to the following instruction starts a new basic block.
  // The join must inherit the longer of the two predecessor paths.
  const diamond = "85d2 7420 "+"eb00".repeat(80)+"cc";
  verify(diamond,1,64);
  verify(diamond,0,48);
  verify("eb00 4801d0 ffca 75f9 cc",1000,2);
  verify("eb00 480301 eb00 ffca 75f7 cc",1000,6); // two-block back edge
});

test("a code write or a new code mark on another CPU requires resynchronization", () => {
  const fn = compile(fib);
  reset([1n, 17n]);
  for (const ptr of [oracle.markEpoch(), oracle.codeEpoch()]) {
    const epoch = new BigUint64Array(oracle.memory.buffer, Number(ptr), 1);
    Atomics.add(epoch, 0, 1n);
    compare(fn, 100, 0);
    Atomics.sub(epoch, 0, 1n);
  }
});

test("a guard in a later loop iteration restores loop-carried flags and registers", () => {
  // add rax,[rcx] / add rcx,8 / dec edx / jnz. Only two elements fit.
  const fn = compile(hex("480301 4883c108 ffca 75f5 cc"));
  assert.equal(fn.foldedLoops, 0);
  prime();
  view.setBigUint64(4080, 0x7fffffffffffffffn, true);
  view.setBigUint64(4088, 3n, true);
  reset([1n, dataVA + 4080n, 5n]);
  compare(fn, 100, 8, data);
  assert.equal(regs[16], base);
  assert.equal(regs[1], dataVA + 4096n);
  assert.equal(regs[0], 0x8000000000000003n);
});

function loop(text, branch = 0x75) {
  const body = hex(text);
  return compile(Buffer.concat([body, Buffer.from([branch, -body.length - 2, 0xcc])]));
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
    const fn = loop(text);
    assert.equal(fn.foldedLoops, 1, text);
    for (const value of edges) {
      for (const budget of [1, 3, 31, 61, 62, 63, 64, 65, 66, 127, 128, 129, 256, 777]) {
        randomState();
        regs[1] = value;
        regs[2] = 32n;
        const retired = compare(fn, budget);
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
    for (const [body,nonlinear] of [
      ["4801c8 4883c104 4839d1",false],
      ["4801c8 4883e908 4883c203 4839d1",false],
      ["01c8 83c104 83ea02 39d1",false],
      ["01c8 83c104 81f900010000",false],
      ["4831c8 4883e903 4839d1",true],
      ["0fafc0 83c103 83c202 39d1",true],
    ]) {
      const fn = loop(body,cc);
      assert.equal(nonlinear ? fn.unrolledLoops : fn.foldedLoops, 1, body + " cc " + cc);
      for (const start of edges) for (const gap of [-51n,-4n,-1n,0n,1n,4n,51n,252n]) {
        randomState();
        regs[1] = start;
        regs[2] = start + gap;
        compare(fn, 32 + random()%768);
      }
    }
  }
});

test("ordered batching requires a constant stride on both sides of the actual branch", () => {
  for (const body of [
    "4801d9 4839d1", // stride in RBX
    "4831da 48ffc1 4839d1", // nonlinear bound
    "48ffc1 4839d1 4831db", // intervening flag write
    "48ffc1 488b02 4839d1", // observable read
    "4883c104 4839d1 4883c302", // Jcc uses ADD flags
  ]) {
    const fn = loop(body,0x7c);
    assert.equal(fn.unrolledLoops + fn.foldedLoops, 0, body);
    prime();
    reset([4n,0n,dataVA,1n]);
    compare(fn, 512, undefined, data);
  }
});

test("a proven counter unrolls nonlinear register updates within a polling interval", () => {
  for (const text of [
    "4831d0 48ffc9",
    "0fafc0 39d8 0f4cd8 83c101 81f980000000", // min of squared values
    "89c3 c1e305 31d8 48c1ca07 ffc9",
    "0fafc2 09d3 87c2 4883e901",
    "48f7d0 48c1e808 48ffc1 4839d1",
  ]) {
    const fn = loop(text);
    assert.equal(fn.foldedLoops, 0);
    assert.equal(fn.unrolledLoops, 1, text);
    for (const n of [0n,1n,2n,3n,15n,44n,125n,126n,127n,128n,0xffffffffn,0xffffffffffffffffn]) {
      for (const budget of [1,4,16,31,47,61,62,63,64,65,127,160,509,2048]) {
        randomState();
        regs[1] = n;
        regs[2] = 137n;
        compare(fn,budget);
      }
    }
  }
});

test("observable operations and unproven recurrences retain the scalar path", () => {
  for (const text of [
    "4811d0 ffc9", // carry consumed across the back edge
    "488b02 ffc9", "488902 ffc9", // memory effects
    "4801c8 4801d1", // stride depends on a runtime input
    "4831d1 48ffc9", // nonlinear counter
    "0fafc3 4889c1 4883f90c", // nonlinear value feeds the test
    "4889d8 01d3 ffc9", // zero extension feeds a 64-bit consumer
  ]) {
    const fn = loop(text);
    assert.equal(fn.foldedLoops, 0, text);
    assert.equal(fn.unrolledLoops, 0, text);
    prime();
    reset([1n, 80n, dataVA, 4n], 0x203n);
    compare(fn, 500, undefined, data);
  }
});

test("seeded unrolled loops preserve aliased registers and flags", () => {
  const pool = ["0fafc2","4831d8","c1e803","4889d3","0fb6d4","4839c3 480f4cda",
    "21c2","48c1c30b","480fafda","87d8","09da","0fafd8","486bd3fb","4892","8d1442"];
  for (let trial=0; trial<128; ++trial) {
    const count = 1 + (random()>>>29);
    let text = "";
    for (let i=0; i<count; ++i) text += pool[random() % pool.length]+" ";
    const fn = loop(text+"4831c2 48ffc9");
    assert.ok(fn.unrolledLoops + fn.foldedLoops > 0);
    for (let i=0; i<20; ++i) {
      randomState();
      regs[1] = BigInt(1 + random()%220);
      compare(fn, 1 + random()%1500);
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
    const fn = loop(text);
    assert.equal(fn.foldedLoops, 1, text);
    for (let i = 0; i < 20; ++i) {
      randomState();
      const trips = 1 + random() % 200;
      regs[1] = BigInt(trips);
      const budget = 1 + random() % 1024;
      const cost = count + 2;
      compare(fn, budget, cost * Math.min(trips, Math.floor(budget / cost)));
    }
  }
});
