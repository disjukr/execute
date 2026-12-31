// SPDX-License-Identifier: MIT
// Drive production CPUs and the independent interpreter with identical
// guest pages. Compare every frame slot and all writable bytes, including
// the committed prefix of a faulting or interrupted execution.
import assert from "node:assert/strict";
import { PagedCpu, PageSpace } from "../../pulmu/runtime/js/paged.mjs";
import { PC, STOP, FRAME_BYTES, XMM, YMM_HIGH, MXCSR, FCW, FTW, LOCK, LOCK_MASK,
  writeFlags } from "../../pulmu/runtime/js/flat.mjs";
import { bridge } from "./pulmu-moonbit-fixtures.mjs";
import { ReferenceCpu } from "../../pulmu/reference/bridge/cpu.mjs";

export const compiler=bridge("wasm-gc");
export const base=0x140002000n;
export const hex=s=>Buffer.from(s.replaceAll(" ",""),"hex");
export const regs=new BigUint64Array(FRAME_BYTES/8);
export const data=Buffer.alloc(4096);
export const dataVA=0x71000000n;

function machine(tier) {
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const space=new PageSpace(compiler,memory);
  const options={space,maximum:1n,lock:1024n,lockMask:448n,versionedLocks:true};
  const cpu=tier===undefined ? new ReferenceCpu(options) : new PagedCpu(compiler,{
    ...options,tier,deopt:true,warmup:0,follow:"observed",
  });
  return {tier,cpu,space,locks:new BigUint64Array(memory.buffer,1024,64),frame:Buffer.from(memory.buffer,0,FRAME_BYTES),
    bytes:Buffer.from(memory.buffer,4096,4096),code:Buffer.from(memory.buffer,8192,12*4096),
    mappings:new Set()};
}

const reference=machine();
const engines=[0,1,2,3].map(machine);
let entry, label;
export function load(bytes, offset=0, address=dataVA) {
  loadPages([[0,bytes]],offset,address);
}

export function loadPages(parts, offset, address=dataVA) {
  entry=base+BigInt(offset);
  label=parts.map(([rva,body])=>rva.toString(16)+"+"+body.toString("hex")).join("/");
  for (const vm of [reference,...engines]) {
    for (const page of vm.mappings) vm.space.unmap(page);
    vm.mappings.clear();
    vm.space.map(address,4096n,3);
    vm.mappings.add(address);
    vm.code.fill(0xcc);
    const pages=new Map();
    for (const [rva,body] of parts) {
      for (let i=0;i<body.length;) {
        const start=(rva+i)&4095;
        const page=base+BigInt(rva+i-start);
        if (!pages.has(page)) {
          assert(pages.size<6);
          // Adjacent virtual pages must take independent translations.
          const pos=pages.size*8192;
          pages.set(page,pos);
          vm.space.map(page,8192n+BigInt(pos),5);
          vm.mappings.add(page);
        }
        const n=Math.min(body.length-i,4096-start);
        vm.code.set(body.subarray(i,i+n),pages.get(page)+start);
        i+=n;
      }
    }
  }
}

export function mapData(va,rights) {
  for (const vm of [reference,...engines]) {
    vm.space.map(va,4096n,rights);
    vm.mappings.add(va);
  }
}

export function reset(gpr=[],flags=0x202n) {
  regs.fill(0n);
  regs.set(gpr);
  regs[PC]=entry;
  regs[LOCK]=1024n;
  regs[LOCK_MASK]=448n;
  regs[MXCSR]=0x1f80n;
  regs[FCW]=0x37fn;
  regs[FTW]=0xffffn;
  writeFlags(regs,flags);
}

export function randomVectors(word) {
  for (let r=0;r<16;++r) for (const pos of [XMM,YMM_HIGH]) {
    regs[pos+2*r]=word();
    regs[pos+2*r+1]=word();
  }
}

export function compare(budget,expected) {
  function step(vm) {
    vm.cpu.frame.set(regs);
    data.copy(vm.bytes);
    const retired=vm.cpu.run(BigInt(budget));
    for (let i=0;i<64;i+=8) if (vm.locks[i]&1n) assert.fail("held stripe after "+label);
    return retired;
  }
  const retired=step(reference);
  if (expected!==undefined) assert.equal(retired,BigInt(expected),label);
  assert(retired>=0n && retired<=BigInt(budget));
  for (const vm of engines) {
    const actual=step(vm);
    if (actual!==retired || !vm.frame.equals(reference.frame) || !vm.bytes.equals(reference.bytes)) {
      const context="Tier "+vm.tier+" "+label+" pc="+regs[PC].toString(16)+" budget="+budget+
        " stop="+vm.cpu.frame[STOP]+"/"+reference.cpu.frame[STOP];
      assert.equal(actual,retired,context);
      const index=vm.cpu.frame.findIndex((v,i)=>v!==reference.cpu.frame[i]);
      if (index>=0) assert.equal(vm.cpu.frame[index],reference.cpu.frame[index],context+" slot="+index);
      const at=vm.bytes.findIndex((v,i)=>v!==reference.bytes[i]);
      assert.equal(vm.bytes[at],reference.bytes[at],context+" byte="+at);
    }
  }
  regs.set(reference.cpu.frame);
  reference.bytes.copy(data);
  return Number(retired);
}
