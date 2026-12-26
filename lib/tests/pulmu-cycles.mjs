// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import { base, compare, data as stack, hex, loadPages, mapData, regs, reset } from "./pulmu-corpus.mjs";

const other = 0x11000;
const far = other + 0x200000000;
const stackVA = 0x75000000n;
const stackView=new DataView(stack.buffer,stack.byteOffset,stack.length);

function branch(bytes, at, to) {
  const encoded = hex(bytes + " 00000000");
  encoded.writeInt32LE(to - (at + encoded.length), encoded.length - 4);
  return encoded;
}

test("split compares and returns use both nonadjacent code pages", () => {
  const rva=4096-8,sp=stackVA+0x300n;
  const bytes=hex("480fc8 480fc9 4839c8 19c0 83d8ff c3");
  loadPages([[rva,bytes]],rva,stackVA);
  stackView.setBigUint64(0x300,base+0x130n,true);
  for (const n of [0n,1n,255n,256n,0x123456789abcdef0n]) {
    for (const budget of [0,1,5,6,7,100]) {
      reset([n,1n,0n,0n,sp]);
      const cost=Math.min(budget,6);
      compare(cost,cost);
      if (cost===6) assert.equal(regs[16],base+0x130n);
    }
  }
  loadPages([[rva,bytes.subarray(0,8)]],rva,stackVA);
  reset([1n,2n,0n,0n,sp]);
  compare(6,2);
  assert.equal(regs[16],base+4094n);
});

test("a rel32 jump can span the fetch boundary on each lap", () => {
  for (const a of [0x20,4096-5]) {
    const b=other+0x31;
    loadPages([[a,branch("4801d0 e9",a,b)],[b,branch("48ffc2 ffc9 0f85",b,a)]],a);
    for (const n of [1,2,5,25,64]) for (let budget=0;budget<=n*5;++budget) {
      reset([0n,BigInt(n),2n]);
      compare(budget,budget);
      if (budget===n*5) {
        assert.equal(regs[0],BigInt(n*(n+3)/2));
        assert.equal(regs[16],base+BigInt(b+11));
      }
    }
  }
});

test("a cross-page call rejoins both arms of a variable length continuation", () => {
  const a=0x180,b=other+0x10,end=a+2,sp=stackVA+0x400n;
  for (const jump of [hex("41ffe1"),branch("e9",end+11,a)]) {
    const tail=Buffer.concat([hex("f6c101 7402 ffc3 ffc9 74"),Buffer.from([jump.length]),jump]);
    loadPages([[a,hex("ffd2")],[b,hex("4801c8 c3")],[end,tail]],a,stackVA);
    for (const n of [1,2,13,31]) {
      const cost=8*n+Math.ceil(n/2)-1;
      for (let budget=0;budget<=cost;++budget) {
        reset([0n,BigInt(n),base+BigInt(b),0n,sp]);
        regs[9]=base+BigInt(a);
        stack.fill(0x72);
        compare(budget,budget);
      }
      assert.equal(regs[0],BigInt(n*(n+1)/2));
      assert.equal(regs[3],BigInt(Math.ceil(n/2)));
      assert.equal(regs[4],sp);
      assert.equal(regs[16],base+BigInt(end+tail.length));
    }
  }
});

test("a long callee preserves registers at short polling intervals", () => {
  const a=0x110,sp=stackVA+0x500n;
  const body=hex("4801c8".repeat(128)+"c3");
  loadPages([[a,branch("e8",a,other)],[other,body]],a,stackVA);
  for (let budget=0;budget<=130;++budget) {
    reset([1n,3n,0n,0n,sp]);
    compare(budget,budget);
    assert.equal(regs[0],1n+BigInt(Math.max(0,Math.min(128,budget-1))*3));
    assert.equal(regs[4],!budget || budget===130 ? sp : sp-8n);
  }
});

test("indirect calls, jumps and return addresses use the live 64-bit base", () => {
  const a=0x140,b=other+0x40,c=far+0x80,sp=stackVA+0x900n;
  const one=hex("488d05 00000000 41ffe0"),two=hex("4801c8 c3");
  for (const left of [0,other,far]) {
    const target=left+0x40;
    loadPages([[a,hex("ffd2")],[target,one],[c,two]],a,stackVA);
    for (const budget of [1,2,3,4,5]) {
      reset([0n,5n,base+BigInt(target),0n,sp]);
      regs[8]=base+BigInt(c);
      compare(budget,budget);
      assert.equal(regs[4],budget<5?sp-8n:sp);
      assert.equal(stackView.getBigUint64(0x8f8,true),base+BigInt(a+2));
    }
    assert.equal(regs[0],base+BigInt(target+12));
  }
  loadPages([[a,branch("e8",a,b)],[b,hex("41ffe3")],[c,two]],a,stackVA);
  for (const destination of [c,c+16]) {
    reset([0n,5n,0n,0n,sp]);
    regs[11]=base+BigInt(destination);
    compare(2,2);
    assert.equal(regs[16],regs[11]);
    assert.equal(stackView.getBigUint64(0x8f8,true),base+BigInt(a+5));
  }
});

test("an alternating register jump selects both targets within one loop", () => {
  const a=0x120,gate=other+0x30,left=other+0x60,right=other+0x80;
  const tail=branch("ffc9 0f85",a+6,a);
  loadPages([[a,hex("4987d3 41ffd2")],[gate,hex("41ffe3")],
    [left,hex("83c002 c3")],[right,hex("83c003 c3")],[a+6,tail]],a,stackVA);
  for (let budget=1;budget<=70;budget++) {
    reset([0n,10n,base+BigInt(left),0n,stackVA+0x800n]);
    regs[10]=base+BigInt(gate);
    regs[11]=base+BigInt(right);
    stack.fill(0xcc);
    compare(budget,budget);
  }
  assert.equal(regs[0],25n);
  assert.equal(regs[4],stackVA+0x800n);
});

test("a memory-indirect jump rechecks the IAT of a distant NUL scan", () => {
  const entry=0x20,target=far+0x80,iat=base+0x33000n;
  const thunk=branch("ff25",entry,Number(iat-base));
  const tail=hex("48c7c0ffffffff 807c010100 488d4001 75f5 ffe2");
  loadPages([[entry,thunk],[target,tail]],entry,stackVA);
  mapData(iat,1);
  for (const length of [0,1,7,16,17,63,201]) {
    stackView.setBigUint64(0,base+BigInt(target),true);
    stack.fill(1,64);
    stack[64+length]=0;
    for (const budget of [0,1,2,4,5,8,17,49,50,51,89,400,1000]) {
      reset([0n,stackVA+64n,base+0x324n]);
      const cost=Math.min(budget,6+3*length);
      compare(cost,cost);
    }
    assert.equal(regs[0],BigInt(length));
    assert.equal(regs[16],base+0x324n);
    stackView.setBigUint64(0,base+0x400n,true);
    reset([0n,stackVA+64n,base+0x324n]);
    compare(1,1);
    assert.equal(regs[16],base+0x400n);
  }
});

test("an import call and return preserve the continuation on every lap", () => {
  const a=0x40,b=other+0x20,c=far+0x80;
  const caller=Buffer.concat([branch("e8",a,b),hex("41ffc9 75f6")]);
  loadPages([[a,caller],[b,hex("ff23")],[c,hex("48c7c0ffffffff 807c010100 488d4001 75f5 c3")]],a+5,stackVA);
  for (const length of [0,1,16,32,67]) {
    stackView.setBigUint64(8,base+BigInt(c),true);
    stack.fill(1,64,200);
    stack[64+length]=0;
    for (const budget of [0,1,2,3,4,5,6,7,8,9,10,15,21,32,64,127,513,1500]) {
      reset([0n,stackVA+64n,0n,stackVA+8n,stackVA+0x900n]);
      regs[9]=5n;
      const cost=Math.min(budget,4*(9+3*length)+1);
      compare(cost,cost);
    }
    assert.equal(regs[0],BigInt(length));
    assert.equal(regs[4],stackVA+0x900n);
    assert.equal(regs[9],0n);
    assert.equal(regs[16],base+BigInt(a+8));
    stackView.setBigUint64(8,base+BigInt(c+1),true);
    reset([0n,stackVA+64n,0n,stackVA+8n,stackVA+0x900n]);
    regs[9]=5n;
    compare(3,3);
    assert.equal(regs[4],stackVA+0x8f8n);
    assert.equal(regs[16],base+BigInt(b));
    assert.equal(stackView.getBigUint64(0x8f8,true),base+BigInt(a+5));
  }
});
