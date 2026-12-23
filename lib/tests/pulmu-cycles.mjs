// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import { generator, mixedInstruction } from "./pulmu-random.mjs";
import { compilePulmu, compilePulmuTrace } from "../pulmu/compile.js";
import { packPulmu, restorePulmu } from "../pulmu/cache.js";
import { base, code, codePtr, compare, compiler, cpu, hex, oracle, regs, regsPtr, reset } from "./pulmu-harness.mjs";

const other = 0x11000;
const far = other + 0x200000000;
const stackVA = 0x75000000n;
let second, distant, stack, adjacent;
function page(va, mode) {
  return new Uint8Array(oracle.memory.buffer, Number(oracle.page(va, mode)), 4096);
}

function join(parts) {
  return Buffer.concat(parts.map(([rva, bytes, count, prefix = 0]) => {
    const header = Buffer.alloc(16);
    header.writeBigUInt64LE(BigInt(rva));
    header.writeUInt16LE(prefix, 8);
    header.writeUInt16LE(count, 10);
    header.writeUInt32LE(bytes.length, 12);
    return Buffer.concat([header, bytes]);
  }));
}

function trace(parts, end, continuation = false, forward = false, cached, bindings = {}) {
  second ??= page(base + BigInt(other), 10);
  stack ??= page(stackVA, 6);
  if (parts.some(([rva]) => rva >= far)) distant ??= page(base + BigInt(far), 10);
  const pages = new Map([[0,code],[other,second],[far,distant]]);
  for (const [rva, bytes,, prefix = 0] of parts) {
    const start = (rva & 4095) - prefix;
    pages.get(rva - (rva & 4095)).set(bytes.subarray(0,4096-start),start);
    if (bytes.length > 4096-start) {
      assert.ok(rva < 4096);
      adjacent ??= page(base+4096n,10);
      pages.set(4096,adjacent);
      adjacent.set(bytes.subarray(4096-start));
    }
  }
  const bytes = cached ? undefined : compilePulmuTrace(compiler, join(parts), end, {continuation,forward});
  assert.ok(cached || bytes);
  const module = cached ?? new WebAssembly.Module(bytes);
  const inaccessible = new Set();
  const f = new WebAssembly.Instance(module, {env:{
    memory:oracle.memory,
    ...bindings,
    page(ptr, va, span) {
      assert.equal(ptr, cpu);
      const rva = Number(va - base);
      const p = rva - (rva & 4095);
      if (inaccessible.has(p)) return 0n;
      assert.ok((rva & 4095) + Number(span) <= 4096);
      return BigInt(pages.get(p).byteOffset + (rva & 4095));
    },
  }}).exports.f;
  const live = codePtr + (forward ? BigInt(parts[0][0]-(parts[0][3] ?? 0)) : 0n);
  const attempt = (budget, mark = oracle.markEpoch()) =>
    Number(f(regsPtr, cpu, live, BigInt(budget), mark, oracle.stripes(), oracle.pairLock()));
  return {inaccessible, bytes, attempt, run:budget => Math.max(0, attempt(budget))};
}

function branch(bytes, at, to) {
  const encoded = hex(bytes + " 00000000");
  encoded.writeInt32LE(to - (at + encoded.length), encoded.length - 4);
  return encoded;
}

test("a comparison spanning two code pages guards both mappings before committing flags", async () => {
  const rva = 4096-8;
  const bytes = hex("480fc8 480fc9 4839c8 19c0 83d8ff c3");
  const tier = process.env.PULMU_TEST_TIER ?? "tier1";
  const product = compilePulmu(compiler,bytes,0,{tier,rva});
  assert.equal(product.span,bytes.length);
  const saved = await packPulmu("build","fixture",rva,{...product,source:bytes});
  const load = bytes => restorePulmu("build",{key:"fixture",rva,tier,bytes},saved);
  const hit = await load(bytes);
  assert.equal(hit.cache,"disk");
  const changed = Buffer.from(bytes);
  changed[8] ^= 1;
  assert.equal(await load(changed),undefined);
  const fn = trace([[rva,bytes,6]],undefined,false,true,hit.module);
  assert.notEqual(adjacent.byteOffset,code.byteOffset+4096);
  const sp = stackVA+0x300n;
  new DataView(stack.buffer,stack.byteOffset).setBigUint64(0x300,base+0x130n,true);
  oracle.probe(sp,false);
  for (const n of [0n,1n,255n,256n,0x123456789abcdef0n]) {
    for (const budget of [0,1,5,6,7,100]) {
      reset([n,1n,0n,0n,sp]);
      regs[16] += BigInt(rva);
      compare(fn,budget,budget >= 6 ? 6 : 0);
    }
  }
  reset([0n,1n,0n,0n,sp]);
  regs[16] += BigInt(rva);
  const before = regs.slice();
  fn.inaccessible.add(4096);
  assert.equal(fn.attempt(100),0);
  fn.inaccessible.clear();
  for (const [data,at] of [[code,rva],[code,4095],[adjacent,0],[adjacent,6]]) {
    data[at] ^= 1;
    assert.equal(fn.attempt(100),-1);
    data[at] ^= 1;
  }
  for (const delta of [-1n,1n]) {
    regs[16] += delta;
    assert.equal(fn.attempt(100),0);
    regs[16] -= delta;
  }
  assert.deepEqual(regs.slice(),before);
});

test("an interior entry can jump backward across its original offset and read RIP at a page split", () => {
  const bytes = hex("ffc9 4801d0 85c9 75f7 488d0d 34120000 eb10");
  const offset = 5;
  for (let split = offset+1;split<bytes.length;++split) {
    const rva = 4096-split+offset;
    const product = compilePulmu(compiler,bytes,offset,{tier:process.env.PULMU_TEST_TIER,rva});
    assert.equal(product.span,bytes.length);
    assert.equal(product.prefix,offset);
    const fn = trace([[rva,bytes,1,offset]],undefined,false,true,new WebAssembly.Module(product.wasm));
    for (const budget of [0,1,2,3,4,5,7,8,10,16,34,50]) {
      reset([0n,3n,7n]);
      regs[16] += BigInt(rva);
      compare(fn,budget,budget >= 16 ? 16 : undefined);
    }
  }
});

test("a jump to a cold page cannot disable the loop on the entry page", () => {
  const rva = 4096-32;
  const bytes = Buffer.alloc(108,0xcc);
  // Loop until ECX reaches zero. A rare JL jumps beyond the page.
  hex("ffc9 7c60 75fa eb10").copy(bytes);
  hex("31c0 eb10").copy(bytes,100);
  const product = compilePulmu(compiler,bytes,0,{tier:process.env.PULMU_TEST_TIER,rva});
  assert.equal(product.span,8);
  const module = new WebAssembly.Module(product.wasm);
  assert.deepEqual(WebAssembly.Module.imports(module).map(i=>i.name),["memory"]);
  const fn = trace([[rva,bytes.subarray(0,product.span),1]],undefined,false,true,module);
  for (const n of [0,1,4,80]) {
    reset([42n,BigInt(n)]);
    regs[16] += BigInt(rva);
    compare(fn,1000,n === 0 ? 2 : n*3+1);
    assert.equal(regs[16],base+BigInt(rva+(n === 0 ? 100 : 24)));
  }
});

test("a cycle can split the encoding of a direct branch across code pages", () => {
  const a = 4096-5, b = other+0x31;
  const fn = trace([[a,branch("4801d0 e9",a,b),2],[b,branch("48ffc2 ffc9 0f85",b,a),3]]);
  reset([0n,8n,2n]);
  regs[16] += BigInt(a);
  fn.inaccessible.add(4096);
  compare(fn,50,0);
  fn.inaccessible.clear();
  adjacent[0] ^= 1;
  assert.equal(fn.attempt(50),-1);
  adjacent[0] ^= 1;
  compare(fn,50,39); // the last branch exits before committing a wrong prediction
});

test("a cycle checks every page before entry and stops before a changed branch", () => {
  const a = 0x20, b = other + 0x31;
  const fn = trace([
    [a, branch("4801d0 e9", a, b), 2],
    [b, branch("48ffc2 ffc9 0f85", b, a), 3],
  ]);
  for (const n of [1,2,18]) {
    for (const budget of [0,4,5,6,8,17,18,19,26,89,90,1000]) {
      reset([0n,BigInt(n),2n],0x108d7n);
      regs[16] += BigInt(a);
      const expected = Math.min(Math.floor(budget/5)*5, n*5-1);
      compare(fn,budget,expected);
      if (expected === n*5-1) assert.equal(regs[16], base + BigInt(b + 5));
    }
  }
  reset([0n,8n,2n]);
  regs[16] += BigInt(a);
  const before = regs.slice();
  for (const p of [0,other]) {
    fn.inaccessible.add(p);
    assert.equal(fn.attempt(500),0);
    fn.inaccessible.clear();
  }
  for (const [bytes, offset] of [[code,a],[second,b & 4095],[second,(b & 4095)+10]]) {
    bytes[offset] ^= 1;
    assert.equal(fn.attempt(500),-1);
    bytes[offset] ^= 1;
  }
  assert.deepEqual(regs.slice(), before);
  regs[16] += 1n;
  compare(fn,500,0);
});

test("a disk trace checks every member, path shape and return RVA, then guards the live maps again", async () => {
  const a = 0x20, b = other+0x18;
  const parts = [[a, branch("4801d0 e9",a,b),2],[b,branch("48ffc2 ffc9 0f85",b,a),3]];
  const source = join(parts);
  const req = {key:"fixture",rva:a,tier:"trace",bytes:source};
  const artifact = {tier:"trace",source,span:source.length,prefix:0,foldedLoops:0,unrolledLoops:0};
  const saved = await packPulmu("build",req.key,a,{...artifact,wasm:trace(parts).bytes});
  const load = (patch, record = saved) => restorePulmu("build",{...req,...patch},record);
  const hit = await load({});
  assert.equal(hit.cache,"disk");
  const named = await packPulmu("build",req.key,a,{...artifact,wasm:saved.wasm,variant:"first"});
  assert.equal((await load({variant:"first"},named)).cache,"disk");
  assert.equal(await load({variant:"second"},named),undefined);
  assert.equal(await load({variant:"second"},{...named,tier:"trace:second"}),undefined);
  const live = trace(parts,undefined,false,false,hit.module);
  reset([0n,8n,2n]);
  regs[16] += BigInt(a);
  live.inaccessible.add(other);
  assert.equal(live.attempt(50),0);
  live.inaccessible.clear();
  second[b & 4095] ^= 1;
  assert.equal(live.attempt(50),-1);
  second[b & 4095] ^= 1;
  compare(live,50,39);
  for (const pos of [0,10,16,16+parts[0][1].length,source.length-1]) {
    const bytes = Buffer.from(source);
    bytes[pos] ^= 1;
    assert.equal(await load({bytes}),undefined);
  }
  for (const patch of [{end:0n},{tier:"tier2"},{bytes:Buffer.concat([source,hex("90")])}])
    assert.equal(await load(patch),undefined);
  const call = [[a,branch("e8",a,b),1],[b,hex("c3"),1]];
  const end = BigInt(a+5), bytes = join(call);
  const open = await packPulmu("build",req.key,a,{...artifact,source:bytes,span:bytes.length,
    returnRva:Number(end),wasm:trace(call,end).bytes});
  assert.equal((await load({bytes,end},open)).cache,"disk");
  assert.equal(await load({bytes},open),undefined);
  assert.equal(await load({bytes,end:end+1n},open),undefined);
  assert.equal(await load({bytes,end:end+1n},{...open,returnRva:Number(end+1n)}),undefined);
});

test("indirect calls and returns check predictions before changing the guest stack", () => {
  const a = 0x100, b = other + 0x30;
  const sp = stackVA + 0x600n;
  const start = () => {
    reset([0n,10n,base + BigInt(b),0n,sp]);
    regs[16] += BigInt(a);
    stack.fill(0xcc);
    oracle.probe(stackVA,0);
    oracle.probe(stackVA,1);
  };
  for (const [call, length] of [[hex("ffd2"),2],[branch("e8",a,b),5]]) {
    const parts = [
      [a, call, 1],
      [b, hex("4801c8 c3"), 2],
      [a + length, branch("ffc9 0f85",a + length,a), 2],
    ];
    const fn = trace(parts);
    for (const budget of [4,5,9,16,30,49,50,500]) {
      start();
      compare(fn,budget,Math.min(Math.floor(budget/5)*5,49),stack);
    }
    start();
    oracle.flush(stackVA);
    compare(fn,500,0,stack);
    if (length === 2) {
      start();
      regs[2] += 1n;
      compare(fn,500,0,stack);
      assert.equal(regs[4],sp);
    }
    // Write over the return address in the callee. Commit the write
    // exactly once, leave the stack pointer on the changed address.
    parts[1] = [b, hex("48ff0424 c3"), 2];
    const overwritten = trace(parts);
    start();
    compare(overwritten,500,2,stack);
    assert.equal(regs[4],sp - 8n);
    assert.equal(regs[16],base + BigInt(b + 4));
  }
});

test("packaged CALLs preserve callee branches, nested exits, polls and the live return slot", () => {
  const a = 0x110, sp = stackVA+0x600n;
  for (const b of [0x40, other+0x180]) {
    const header = branch("4889d0 e8",a,b);
    // The null argument goes to RET. Other inputs take a counted loop.
    const body = hex("4885c9 7407 4801c8 ffc9 75f9 c3");
    for (const tail of [body,hex("4885c9 7401 c3 e8a0010000")]) {
      const parts = [[a,header,2],[b,tail,tail === body ? 6 : 4]];
      const compile = (p,opts) => compilePulmuTrace(compiler,join(p),undefined,{direct:true,...opts});
      const module = new WebAssembly.Module(compile(parts));
      const fn = trace(parts,undefined,false,true,module);
      for (const arg of [0,1,5,65]) for (const budget of [0,1,2,3,4,5,8,11,63,64,65,250]) {
        reset([0n,BigInt(arg),7n,0n,sp]);
        regs[16] += BigInt(a);
        stack.fill(0xcc);
        oracle.probe(stackVA,0);
        oracle.probe(stackVA,1);
        compare(fn,budget,undefined,stack);
        if (budget === 250) {
          const nested = !arg && tail !== body;
          assert.equal(regs[16],base+BigInt(nested ? b+tail.length+0x1a0 : a+header.length));
          assert.equal(regs[4],nested ? sp-16n : sp);
        }
      }
      assert.equal(compile(parts,{forward:true}),null);
      assert.equal(compile([[a,header,1],parts[1]]),null);
      assert.equal(compile([[a,Buffer.concat([header,hex("90")]),3],parts[1]]),null);
      assert.equal(compile([[a,branch("e8",a,a+1),1],[a+1,tail,4]]),null);
    }
  }
});

test("a checked DLL return enters the caller CFG only for the original live stack target", () => {
  const a = 0x180, sp = stackVA+0x780n;
  for (const b of [0x40,other+0x3a]) {
    const header = branch("4831c0 e8",a,b);
    const tail = hex("4885c0 7403 4801ca c3");
    const source = Buffer.concat([header,tail]);
    const parts = [[a,source,2],[b,hex("4885c9 7403 4889c8 c3"),4]];
    const compile = (list,resumeAt=header.length) =>
      compilePulmuTrace(compiler,join(list),undefined,{direct:true,resumeAt});
    for (const offset of [-1,1,header.length-1,header.length+1,source.length,0xffffffff])
      assert.equal(compile(parts,offset),null);
    const fn = trace(parts,undefined,false,true,new WebAssembly.Module(compile(parts)));
    const prepare = arg => {
      reset([13n,arg,7n,0n,sp]);
      regs[16] += BigInt(a);
      stack.fill(0xcc);
      new DataView(stack.buffer,stack.byteOffset,4096).setBigUint64(0x780,base+0xa17n,true);
      oracle.probe(stackVA,0);
      oracle.probe(stackVA,1);
    };
    for (const arg of [0n,1n,0x1000000n]) for (let budget = 0; budget <= 13; budget++) {
      prepare(arg);
      compare(fn,budget,undefined,stack);
      if (budget >= 10) {
        assert.equal(regs[2],7n+arg);
        assert.equal(regs[4],sp+8n);
        assert.equal(regs[16],base+0xa17n);
      }
    }
    prepare(1n);
    code[a+header.length] ^= 1;
    assert.equal(fn.attempt(50),-1);
    code[a+header.length] ^= 1;
    const alternate = [parts[0],[b,hex("48891424 c3"),2]];
    const changed = trace(alternate,undefined,false,true,new WebAssembly.Module(compile(alternate)));
    prepare(1n);
    compare(changed,50,3,stack);
    assert.equal(regs[4],sp-8n);
    assert.equal(regs[16],base+BigInt(b+4));
  }
});

test("an inlined call runs once and guards indirect targets, stack reads and return addresses", () => {
  const a = 0x120, sp = stackVA + 0x600n;
  for (const [b,caller] of [[other,branch("b903000000 e8",a,other)],[far,hex("b903000000 ffd2")]]) {
    const resume = BigInt(a + caller.length);
    const start = () => {
      reset([0xfeedn,0n,base + BigInt(b),0n,sp]);
      regs[16] += BigInt(a);
      stack.fill(0xcc);
      oracle.probe(stackVA,0);
      oracle.probe(stackVA,1);
    };
    // Caller sets ECX. The callee's branch folds in the combined block.
    // cmp ecx,3; jne elsewhere; add rax,rcx; ret
    const parts = [[a,caller,2],[b,hex("83f903 7510 4801c8 c3"),4]];
    const fn = trace(parts,resume);
    for (const budget of [0,1,5,6,7,127,1000]) {
      start();
      compare(fn,budget,budget < 6 ? 0 : 6,stack);
      if (budget >= 6) assert.equal(regs[16],base+resume);
    }
    start();
    if (b === far) {
      regs[2] += 8n;
      compare(fn,100,1,stack);
      assert.equal(regs[4],sp);
      start();
    }
    oracle.flush(stackVA);
    compare(fn,100,1,stack);
    start();
    fn.inaccessible.add(b);
    compare(fn,100,0,stack);
    fn.inaccessible.clear();
    const bytes = b === far ? distant : second;
    bytes[0] ^= 1;
    assert.equal(fn.attempt(100),-1);
    bytes[0] ^= 1;
    const overwritten = trace([[a,caller,2],[b,hex("48ff0424 c3"),2]],resume);
    start();
    compare(overwritten,100,3,stack);
    assert.equal(regs[4],sp-8n);
    assert.equal(regs[16],base+BigInt(b+4));
    const invalidAfterRelocation = trace(parts,(1n << 47n) - 1n);
    start();
    compare(invalidAfterRelocation,100,0,stack);
    for (const invalid of [1n << 47n,-1n,1n << 64n,null,42])
      assert.equal(compilePulmuTrace(compiler,join(parts),invalid),null);
  }
});

test("an inlined call rejoins both arms of a variable-length continuation with exact guest state", () => {
  const a = 0x180, b = other+0x10, end = a+2;
  const sp = stackVA+0x400n;
  const start = (count, offset=0) => {
    reset([0n,BigInt(count),base+BigInt(b),0n,sp]);
    regs[16] += BigInt(a);
    regs[9] = base+BigInt(a+offset);
    stack.fill(0x72);
    oracle.probe(stackVA,0);
    oracle.probe(stackVA,1);
  };
  for (const jump of [hex("41ffe1"),branch("e9",end+11,a)]) {
    // test cl,1; je even; inc ebx; even: dec ecx; je done; jmp caller
    const tail = Buffer.concat([hex("f6c101 7402 ffc3 ffc9 74"),Buffer.from([jump.length]),jump]);
    const parts = [[a,hex("ffd2"),1],[b,hex("4801c8 c3"),2],[end,tail,5]];
    const fn = trace(parts,BigInt(end),true);
    for (const n of [1,2,13,31]) {
      for (let budget=0; budget<=280; ++budget) {
        start(n);
        compare(fn,budget,undefined,stack);
        if (budget !== 280) continue;
        assert.equal(regs[0],BigInt(n*(n+1)/2));
        assert.equal(regs[3],BigInt(Math.ceil(n/2)));
        assert.equal(regs[4],sp);
        assert.equal(regs[16],base+BigInt(end+tail.length));
      }
    }
    if (jump.length === 3) {
      start(6,1);
      compare(fn,300,7,stack);
      assert.equal(regs[16],base+BigInt(end+11));
    }
    start(6);
    code[end+4] ^= 1;
    assert.equal(fn.attempt(300),-1);
    code[end+4] ^= 1;
    assert.equal(compilePulmuTrace(compiler,join(parts),BigInt(end+1),{continuation:true}),null);
  }
});

test("an inlined callee preserves live inputs and partial progress across the polling boundary", () => {
  const a = 0x110, sp = stackVA + 0x500n;
  const body = hex("4801c8".repeat(128)+"c3");
  const fn = trace([[a,branch("e8",a,other),1],[other,body,129]],BigInt(a+5));
  for (let budget=0;budget<=135;++budget) {
    reset([1n,2n,0n,0n,sp]);
    regs[16] += BigInt(a);
    stack.fill(0xcd);
    oracle.probe(stackVA,0);
    oracle.probe(stackVA,1);
    compare(fn,budget,budget >= 130 ? 130 : Math.floor(budget/64)*64,stack);
  }
});

test("a single trace module can bind independent image bases for calls, RIP accesses and side exits", async () => {
  const a = 0x140, b = 0x40, c = 0x80, sp = stackVA+0x900n;
  const call = hex("ffd2"), one = hex("488d05 00000000 41ffe0"), two = hex("4801c8 c3");
  const encoded = [[a,call,1],[0x100000000+b,one,2],[0x200000000+c,two,2]];
  const end = BigInt(a+2);
  const source = join(encoded), images = ["left","right"];
  const wasm = compilePulmuTrace(compiler,source,end,{bound:true});
  const artifact = {tier:"trace",source,wasm,images,returnRva:Number(end),span:source.length,prefix:0,foldedLoops:0,unrolledLoops:0};
  const saved = await packPulmu("build","caller",a,artifact);
  const restore = (change,record=saved) => restorePulmu("build",
    {key:"caller",rva:a,tier:"trace",bytes:source,images,end,...change},record);
  for (const change of [{images:["right","left"]},{images:["left"]},{images:["left","new"]},{forward:true}]) {
    assert.equal(await restore(change),undefined);
    assert.equal(await restore(change,{...saved,...change}),undefined);
  }
  const bad = await packPulmu("build","caller",a,{...artifact,images:["left"]});
  assert.equal(await restore({images:["left"]},bad),undefined);
  const {module} = await restore({},structuredClone(saved));
  assert.deepEqual(WebAssembly.Module.imports(module).map(i=>i.name),["memory","page","1","2"]);
  for (const [left,right] of [[other,far],[far,other]]) {
    const parts = [[a,call,1],[left+b,one,2],[right+c,two,2]];
    const fn = trace(parts,end,false,false,module,{1:base+BigInt(left),2:base+BigInt(right)});
    const start = () => {
      reset([0n,5n,base+BigInt(left+b),0n,sp]);
      regs[8] = base+BigInt(right+c);
      regs[16] += BigInt(a);
      stack.fill(0xcc);
      oracle.probe(stackVA,0);
      oracle.probe(stackVA,1);
    };
    for (const budget of [0,1,4,5,999]) {
      start();
      compare(fn,budget,budget < 5 ? 0 : 5,stack);
      if (budget >= 5) assert.equal(regs[0],base+BigInt(left+b+12));
    }
    start();
    regs[8] += 1n;
    compare(fn,10,2,stack);
    assert.equal(regs[16],base+BigInt(left+b+7));
    start();
    fn.inaccessible.add(right);
    compare(fn,10,0,stack);
  }
  for (const gap of [[encoded[1],encoded[2]],[encoded[0],encoded[2]]])
    assert.equal(compilePulmuTrace(compiler,join(gap),end,{bound:true}),null);
});

test("bound cyclic laps and conditional rel32 exits keep the image of the original instruction", () => {
  const entry = 0x50, callee = 0x100, sp = stackVA+0x880n;
  const call = hex("ffd2"), body = hex("4801c8 c3");
  const tail = branch("ffc9 0f85",entry+2,entry);
  const cycle = [[entry,call,1],[0x100000000+callee,body,2],[entry+2,tail,2]];
  const binary = compilePulmuTrace(compiler,join(cycle),undefined,{bound:true});
  const module = new WebAssembly.Module(binary);
  const jump = hex("ff23");
  const external = Buffer.concat([branch("4885c9 0f84",callee,-0x200),hex("ffe2")]);
  const linked = compilePulmuTrace(compiler,join([[entry,jump,1],[0x100000000+callee,external,1]]),
    undefined,{bound:true,forward:true});
  const forward = new WebAssembly.Module(linked);
  for (const page of [far,other]) {
    const baseOfDll = base+BigInt(page);
    const dest = baseOfDll+BigInt(callee);
    const fn = trace([[entry,call,1],[page+callee,body,2],[entry+2,tail,2]],
      undefined,false,false,module,{1:baseOfDll});
    for (let budget=0; budget<31;++budget) {
      reset([0n,6n,dest,0n,sp]);
      regs[16] += BigInt(entry);
      oracle.probe(stackVA,0);
      oracle.probe(stackVA,1);
      compare(fn,budget,Math.min(29,Math.floor(budget/5)*5),stack);
    }
    const branchOut = trace([[entry,jump,1],[page+callee,external,1]],
      undefined,false,true,forward,{1:baseOfDll});
    for (const arg of [0n,1n]) {
      reset([0n,arg,base+0x700n,stackVA,sp]);
      regs[16] += BigInt(entry);
      new DataView(stack.buffer,stack.byteOffset,8).setBigUint64(0,dest,true);
      compare(branchOut,40,arg ? 4 : 3,stack);
      assert.equal(regs[16],arg ? base+0x700n : baseOfDll-0x200n);
    }
  }
});

test("a rebound import jump keeps the DLL base on negative RIP displacements and guarded returns", () => {
  const a = 0x140, b = 0x220, c = 0x80;
  const caller = branch("e8",a,b), jump = hex("ff23");
  // LEA RAX,[RIP-0x200]. A negative RVA still belongs to the DLL.
  const body = hex("488d05 00feffff 4885c9 7403 4801c8 c3");
  const encoded = [[a,caller,1],[b,jump,1],[0x100000000+c,body,1]];
  const wasm = compilePulmuTrace(compiler,join(encoded),undefined,{bound:true,forward:true});
  const module = new WebAssembly.Module(wasm);
  for (const page of [far,other]) {
    const parts = [[a,caller,1],[b,jump,1],[page+c,body,1]];
    const fn = trace(parts,undefined,false,true,module,{1:base+BigInt(page)});
    const slot = new DataView(stack.buffer,stack.byteOffset,8);
    const dest = base+BigInt(page+c);
    const start = (arg=0n) => {
      reset([0n,arg,0n,stackVA,stackVA+0x880n]);
      regs[16] += BigInt(a);
      slot.setBigUint64(0,dest,true);
      oracle.probe(stackVA,0);
      oracle.probe(stackVA,1);
    };
    for (const arg of [0n,9n]) for (let budget=0;budget<10;++budget) {
      start(arg);
      compare(fn,budget,undefined,stack);
      if (budget === 9) {
        assert.equal(regs[0],dest+7n-0x200n+arg);
        assert.equal(regs[16],base+BigInt(a+5));
      }
    }
    start();
    slot.setBigUint64(0,dest+1n,true);
    compare(fn,100,1,stack);
    assert.equal(regs[16],base+BigInt(b));
  }
});

test("a shared register jump guards the live target after the caller commits its stack write", () => {
  const a = 0x70, b = other+0x70, c = far+0x100;
  const call = branch("e8",a,b), jump = hex("41ffe3"), leaf = hex("4801c8 c3");
  const fn = trace([[a,call,1],[b,jump,1],[c,leaf,1]],undefined,false,true);
  assert.equal(oracle.probe(stackVA,0),1);
  assert.equal(oracle.probe(stackVA,1),1);
  for (const target of [base+BigInt(c),base+BigInt(c+1),1n<<48n]) {
    for (const budget of [0,1,2,3,4,5,20]) {
      reset([1n,2n,0n,0n,stackVA+0x900n]);
      regs[11] = target;
      regs[16] += BigInt(a);
      compare(fn,budget,budget < 2 ? 0 : target !== base+BigInt(c) ? 1 : budget >= 4 ? 4 : 2,stack);
    }
  }
  const stub = trace([[a,jump,1],[c,leaf,1]],undefined,false,true);
  reset();
  regs[16] += BigInt(a);
  compare(stub,10,0);
  regs[11] = base+BigInt(c);
  code[a+2] ^= 1;
  assert.equal(stub.attempt(10),-1);
  code[a+2] ^= 1;
});

test("an alternating jump trace guards each occurrence with its own target", () => {
  const a = 0x120, gate = other+0x30, left = other+0x60, right = other+0x80;
  // XCHG R11,RDX / CALL R10 / JMP R11 / ADD EAX,n / RET / DEC ECX / JNZ.
  const call = [a,hex("4987d3 41ffd2"),2], jump = [gate,hex("41ffe3"),1];
  const tail = [a+6,branch("ffc9 0f85",a+6,a),2];
  const fn = trace([call,jump,[left,hex("83c002 c3"),2],tail,
    call,jump,[right,hex("83c003 c3"),2],tail]);
  const start = () => {
    reset([0n,10n,base+BigInt(left),0n,stackVA+0x800n]);
    regs[10] = base+BigInt(gate);
    regs[11] = base+BigInt(right);
    regs[16] += BigInt(a);
    stack.fill(0xcc);
    oracle.probe(stackVA,0);
    oracle.probe(stackVA,1);
  };
  for (let budget=0;budget<=72;++budget) {
    start();
    compare(fn,budget,Math.min(69,Math.floor(budget/14)*14),stack);
  }
  for (const bad of [2,11]) {
    start();
    regs[bad] += 1n;
    compare(fn,70,bad === 2 ? 2 : 9,stack);
    assert.equal(regs[16],base+BigInt(gate));
  }
  start();
  second[(right&4095)+2] ^= 1;
  assert.equal(fn.attempt(70),-1);
  second[(right&4095)+2] ^= 1;
});

test("a memory-indirect jump joins a distant vectorized callee and rechecks the IAT", () => {
  const entry = 0x20;
  const target = far + 0x80;
  const iat = base + 0x33000n;
  const thunk = branch("ff25",entry,Number(iat-base));
  const tail = hex("48c7c0ffffffff 807c010100 488d4001 75f5 ffe2");
  const fn = trace([[entry,thunk,1],[target,tail,1]],undefined,false,true);
  assert.ok(Buffer.from(fn.bytes).includes(hex("fd23fd64")));
  assert.equal(oracle.probe(stackVA,0),1);
  const slot = new DataView(stack.buffer,page(iat,6).byteOffset,8);
  assert.equal(oracle.probe(iat,0),1);
  const start = () => {
    reset([0n,stackVA+64n,base+0x324n]);
    regs[16] += BigInt(entry);
  };
  slot.setBigUint64(0,base+BigInt(target),true);
  for (const length of [0,1,7,16,17,63,201]) {
    stack.fill(1,64);
    stack[64+length] = 0;
    for (const budget of [0,1,2,4,5,8,17,49,50,51,89,400,1000]) {
      start();
      compare(fn,budget,undefined,stack);
      if (budget === 1000) {
        assert.equal(regs[0],BigInt(length));
        assert.equal(regs[16],base+0x324n);
      }
    }
  }
  start();
  slot.setBigUint64(0,base+BigInt(target+1),true);
  compare(fn,100,0,stack);
  slot.setBigUint64(0,base+BigInt(target),true);
  fn.inaccessible.add(far);
  compare(fn,100,0,stack);
  fn.inaccessible.clear();
  distant[0x80] ^= 1;
  assert.equal(fn.attempt(100),-1);
  distant[0x80] ^= 1;
  code[entry] ^= 1;
  assert.equal(fn.attempt(100),-1);
  code[entry] ^= 1;
  assert.equal(regs[16],base+BigInt(entry));
  for (const bad of [hex("ffe2 90"),hex("ff21 90"),hex("ff11")])
    assert.equal(compilePulmuTrace(compiler,join([[entry,bad,1],[target,tail,1]]),undefined,{forward:true}),null);
});

test("a call through an import jump can return to the start of a variable-length loop", () => {
  const a = 0x40, b = other + 0x20, c = far + 0x80;
  const caller = Buffer.concat([branch("e8",a,b),hex("41ffc9 75f6")]);
  const fn = trace([[a+5,caller,3,5],[b,hex("ff23"),1],[c,hex("48c7c0ffffffff 807c010100 488d4001 75f5 c3"),1]],
    undefined,false,true);
  const stackView = new DataView(stack.buffer,stack.byteOffset,4096);
  assert.equal(oracle.probe(stackVA,0),1);
  assert.equal(oracle.probe(stackVA,1),1);
  const start = () => {
    reset([0n,stackVA+64n,0n,stackVA+8n,stackVA+0x900n]);
    regs[9] = 5n;
    regs[16] = base+BigInt(a+5);
  };
  stackView.setBigUint64(8,base+BigInt(c),true);
  for (const length of [0,1,16,32,67]) {
    stack.fill(1,64,200);
    stack[64+length] = 0;
    for (const budget of [0,1,2,3,4,5,6,7,8,9,10,15,21,32,64,127,513,1500]) {
      start();
      compare(fn,budget,undefined,stack);
      if (budget === 1500) {
        assert.equal(regs[0],BigInt(length));
        assert.equal(regs[4],stackVA+0x900n);
        assert.equal(regs[9],0n);
        assert.equal(regs[16],base+BigInt(a+8));
      }
    }
  }
  // A changed import target is discovered after the actual CALL. It
  // must resume at the thunk with precisely one pushed return address.
  start();
  stackView.setBigUint64(8,base+BigInt(c+1),true);
  compare(fn,100,3,stack);
  assert.equal(regs[4],stackVA+0x8f8n);
  assert.equal(regs[16],base+BigInt(b));
  assert.equal(stackView.getBigUint64(0x8f8,true),base+BigInt(a+5));
});

test("a trace calls a distant DLL and exits on a changed target, byte or page", () => {
  const a = 0x100, b = far + 0x30, sp = stackVA + 0x600n;
  const fn = trace([[a,hex("ffd2"),1],[b,hex("4801c8 c3"),2],
                    [a+2,branch("ffc9 0f85",a+2,a),2]]);
  const start = () => {
    reset([0n,10n,base + BigInt(b),0n,sp]);
    regs[16] += BigInt(a);
    stack.fill(0xcc);
    oracle.probe(stackVA,0);
    oracle.probe(stackVA,1);
  };
  start();
  compare(fn,500,49,stack);
  start();
  regs[2] -= 0x200000000n;
  compare(fn,500,0,stack);
  start();
  fn.inaccessible.add(far);
  compare(fn,500,0,stack);
  fn.inaccessible.clear();
  distant[0x30] ^= 1;
  assert.equal(fn.attempt(500),-1);
  assert.equal(regs[4],sp);
  distant[0x30] ^= 1;
});

test("a trace keeps RIP-relative addresses, early prefixes and bounded polling intervals", () => {
  const a = 0x40, b = other + 0x18;
  // An entry jumps back to the LEA before falling out through a near JMP.
  const first = Buffer.concat([hex("488d0508000000"),branch("e9",a-5,b),hex("ebf2")]);
  const secondPart = Buffer.concat([Buffer.alloc(65,0x90),branch("ffc9 0f85",b+65,a)]);
  const fn = trace([[a,first,3,12],[b,secondPart,67]]);
  for (const budget of [63,64,65,69,70,135,140,256,1000]) {
    reset([0n,3n]);
    regs[16] += BigInt(a);
    const n = compare(fn,budget,undefined,stack);
    if (budget === 63) assert.equal(n,0);
    else {
      assert.equal(regs[0],base+BigInt(a+3));
      assert.ok(n >= 64);
      if (budget >= 210) assert.equal(n,209);
    }
  }
  reset([0n,3n]);
  regs[16] += BigInt(a);
  code[a-12] ^= 1;
  assert.equal(fn.attempt(500),-1);
  code[a-12] ^= 1;
});

test("a trace polls the code mark epoch within a long lap and between short laps", () => {
  const epoch = new BigUint64Array(oracle.memory.buffer, Number(oracle.markEpoch()), 1);
  const a = 0x20;
  for (const nops of [0,60,61,62,190]) {
    // The guest increments the word used as a mock code mark epoch.
    const fn = trace([[a,branch("48ff01 e9",a,other),2],
      [other,branch("90".repeat(nops)+"e9",other,a),nops+1]]);
    reset([2n,stackVA]);
    regs[16] += BigInt(a);
    oracle.probe(stackVA,0);
    oracle.probe(stackVA,1);
    new DataView(stack.buffer,stack.byteOffset,8).setBigUint64(0,epoch[0],true);
    const run = budget => fn.attempt(budget,BigInt(stack.byteOffset));
    compare({run},500,Math.min(nops+3,64),stack);
  }
});

test("an indirect trace preserves aliased loads, stores and XMM state on every exit", () => {
  const a = 0x10;
  // movdqu xmm0,[rcx]; mov [rdx],rax; movdqu xmm1,[rcx]; pxor xmm0,xmm1;
  // movdqu [rcx],xmm0; add rax,[rdx]; jmp r8
  const fn = trace([[a,hex("f30f6f01 488902 f30f6f09 660fefc1 f30f7f01 480302 41ffe0"),7],
    [other,branch("ffcb 0f85",other,a),2]]);
  for (const offset of [0,1,8,12,24,4089]) {
    for (const n of [1,2,17]) {
      for (const valid of [false,true]) {
        reset([13n,stackVA,stackVA+BigInt(offset),BigInt(n)]);
        regs[8] = base + BigInt(other) + (valid ? 0n : 1n);
        regs[16] += BigInt(a);
        stack.fill(0x53);
        oracle.probe(stackVA,0);
        oracle.probe(stackVA,1);
        compare(fn,500,offset === 4089 ? 1 : valid ? 9*n-1 : 6,stack);
      }
    }
  }
});

test("trace recovery backtracks through internal branches and guards the predicted arm", () => {
  const a = 0x190;
  // test ecx,ecx; je taken; inc eax; nop; taken: dec edx; jmp other
  const fn = trace([[a,branch("85c9 7403 ffc0 90 ffca e9",a,other),4],
    [other,branch("0f85",other,a),1]]);
  for (const count of [0,1,2,13,32]) {
    for (const choice of [0n,1n]) {
      reset([4n,choice,BigInt(count)]);
      regs[16] += BigInt(a);
      compare(fn,200,choice ? 1 : count ? count*5-1 : 200);
    }
  }
  // Both conditional destinations coincide. Either outcome may continue.
  const same = trace([[a,branch("7400 e9",a,other),2],
    [other,branch("e9",other,a),1]]);
  for (const flags of [0x202n,0x242n]) {
    reset([],flags);
    regs[16] += BigInt(a);
    compare(same,48,48);
  }
});

test("a trace rejects truncated metadata and impossible direct edges", () => {
  const a = [0,branch("e9",0,other),1];
  const b = [other,branch("e9",other,0),1];
  const good = join([a,b]);
  for (let i = 0; i < good.length; ++i)
    assert.equal(compilePulmuTrace(compiler,good.subarray(0,i)),null);
  for (const bad of [
    [0,hex("90"),1], [0,hex("cc"),1], [0,a[1],0], [0,a[1],2], [0,a[1],6],
    [0,a[1],1,1], [4094,a[1],1], [0xffffffff,hex("90"),1],
    [0,branch("e8",0,other + 1),1],
  ]) assert.equal(compilePulmuTrace(compiler,join([bad,b])),null);
});

test("seeded open and cyclic cross-page traces agree with kwemu at each guarded prefix", t => {
  const vectors = new BigUint64Array(regs.buffer,regs.byteOffset + oracle.ymmOffset(),64);
  const from = Number(process.env.PULMU_CYCLE_SEED ?? 0);
  const count = Number(process.env.PULMU_CYCLE_CASES ?? 256);
  assert.ok(Number.isSafeInteger(from) && from >= 0 && from <= 0xffffffff);
  assert.ok(Number.isSafeInteger(count) && count > 0);
  const offsets = [0x80,other+0x1f0,0x600,other+0x910];
  let retired = 0;
  for (let i=0; i<count; ++i) {
    const seed = (from + i) >>> 0;
    const {random,byte,word,pick} = generator(seed ^ 0x9bafec1);
    const size = 2 + byte()%3;
    const parts = [];
    for (let j=0; j<size; ++j) {
      const n = 1 + byte()%47;
      const body = Buffer.from(Array.from({length:n},() => mixedInstruction(byte,pick)).flat());
      const start = offsets[j];
      const op = j === size-1 && !(seed & 1) ? "0f8"+(byte() & 15).toString(16) : "e9";
      const edge = branch(op,start+body.length,offsets[(j+1)%size]);
      parts.push([start,Buffer.concat([body,edge]),n+1]);
    }
    try {
      // Exiting to the original PC after one pass must also work without
      // using any loop-carried liveness or executing a second lap.
      const paths = [trace(parts),trace(parts,BigInt(offsets[0]))];
      for (let state=0; state<5; ++state) {
        reset(Array.from({length:16},word),BigInt(0x202 | (random() & 0x108d5)));
        regs[6] = 0x5f0000000n;
        regs[7] = stackVA + BigInt(pick([512,512,513,4000,4087,1]));
        regs[16] += BigInt(offsets[0]);
        for (let j=0; j<vectors.length; ++j) vectors[j] = word();
        stack.fill(byte());
        if (state === 4) oracle.flush(stackVA);
        else {
          oracle.probe(stackVA,0);
          oracle.probe(stackVA,1);
        }
        const budget = pick([63,64,65,127,128,129,430,630,1001]);
        const before = regs.slice(), input = stack.slice();
        for (const fn of paths) {
          regs.set(before);
          stack.set(input);
          if (state === 4) oracle.flush(stackVA);
          retired += compare(fn,budget,undefined,stack);
        }
      }
    } catch (cause) {
      throw Error("PULMU_CYCLE_SEED="+seed+" PULMU_CYCLE_CASES=1",{cause});
    }
  }
  t.diagnostic(count+" paired traces, "+retired+" retired instructions");
});
