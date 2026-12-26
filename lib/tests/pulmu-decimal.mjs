// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import {createHash} from "node:crypto";
import {spawnSync} from "node:child_process";
import test from "node:test";
import {PagedCpu,PageSpace} from "../../pulmu/runtime/js/paged.mjs";
import {PC,STOP,readFlags,writeFlags} from "../../pulmu/runtime/js/flat.mjs";
import {ReferenceCpu} from "../../pulmu/reference/bridge/cpu.mjs";
import {bridge} from "./pulmu-moonbit-fixtures.mjs";

// Exercise all AL values and combinations of incoming AF and CF,
// including carries through AH. Check only architecturally defined
// flags. The upper half of EAX must survive every operation.
function bcdCases() {
  const ops=["27","2f","37","3f","d401","d40a","d40d","d4ff","d500","d501","d50a","d50d","d5ff"];
  const requests=[];
  for(const [id,hex] of ops.entries()) {
    const mask=id<2?0xd5:id<4?0x11:0xc4;
    for (const bits of (id<4?[0,1,16,17]:[0])) for(let lo=0;lo<256;++lo) {
      const hi=[0,1,17,127,129,165,254,255][(lo+(lo>>>3)+bits)&7];
      const eax=(0x52730000|(hi<<8)|lo)>>>0;
      requests.push({id,hex,eax,flags:0x202|bits,mask});
    }
  }
  return requests;
}
function bcdInput(requests) {
  const input=Buffer.alloc(requests.length*12);
  for(const [i,r] of requests.entries()){
    input.writeUInt32LE(r.id,i*12);
    input.writeUInt32LE(r.eax,i*12+4);
    input.writeUInt32LE(r.flags,i*12+8);
  }
  return input;
}

// SHA-256 of the requests followed by the 32-bit CPU's responses.
const expected="5eba2073f07234ef469b710d262eb9c0a48a9cfe2ba1129169be9e88cc9ca8be";
const requests=bcdCases(), input=bcdInput(requests);
let native;
if (process.env.PULMU_DECIMAL_ORACLE) {
  const result=spawnSync(process.env.PULMU_DECIMAL_ORACLE,[],{input,windowsHide:true});
  assert.ifError(result.error);
  assert.equal(result.status,0,result.stderr.toString());
  native=result.stdout;
  assert.equal(native.length,requests.length*8);
  assert.equal(createHash("sha256").update(input).update(native).digest("hex"),expected);
}

const targets=process.env.PULMU_FULL==="1"?["wasm-gc","wasm"]:["wasm-gc"];
for (const target of targets) {
  const mod=bridge(target);
  for (const tier of [-1,0,1,2,3]) {
    if (tier<0 && target!==targets[0]) continue;
    const label=tier<0?"reference":target+" Tier "+tier;
    test("i386 "+label+" decimal adjustments match native AX and defined flags",()=>{
      const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
      const space=new PageSpace(mod,memory);
      const config={space,maximum:1n,longMode:false,lock:1024n,versionedLocks:true};
      const cpu=tier<0?new ReferenceCpu(config):new PagedCpu(mod,{...config,tier,trace:true});
      const base=0x400000n, code=Buffer.from(memory.buffer,4096,4096);
      code.fill(0xcc);
      for (const {hex,id} of requests) code.write(hex,id*16,"hex");
      code.write("d400",256,"hex");
      code.write("d6",272,"hex");
      space.map(base,4096n,5);
      const f=cpu.frame,pristine=f.slice(),output=Buffer.alloc(8);
      const hash=createHash("sha256").update(input);
      for(const [i,r] of requests.entries()){
        const pc=base+BigInt(r.id*16);
        f.set(pristine);
        f[PC]=pc;
        f[0]=BigInt(r.eax);
        writeFlags(f,BigInt(r.flags));
        assert.equal(cpu.run(1n),1n);
        assert.equal(f[PC],pc+BigInt(r.hex.length/2));
        assert.equal(f[STOP],0n);
        output.writeUInt32LE(Number(f[0]),0);
        output.writeUInt32LE(Number(readFlags(f))&r.mask,4);
        if (native) {
          const want=native.subarray(i*8,i*8+8);
          if (!output.equals(want)) assert.deepEqual(output,want,JSON.stringify(r));
        }
        hash.update(output);
      }
      assert.equal(hash.digest("hex"),expected);
      if (tier>0) assert.equal(cpu.counters().retired,BigInt(requests.length));

      // AAM 0 raises #DE without updating AX or the flags.
      f.set(pristine);
      f[PC]=base+256n;
      f[0]=0xabcd1234n;
      writeFlags(f,0xad7n);
      assert.equal(cpu.run(1n),0n);
      assert.equal(f[STOP],17n);
      assert.equal(f[PC],base+256n);
      assert.equal(f[0],0xabcd1234n);
      assert.equal(readFlags(f),0xad7n);
      for (const carry of [0n,1n]) {
        f.set(pristine);
        f[PC]=base+272n;
        f[0]=0xabcdef34n;
        writeFlags(f,0xad6n|carry);
        assert.equal(cpu.run(1n),1n);
        assert.equal(f[0],0xabcdef00n+carry*255n);
        assert.equal(readFlags(f),0xad6n|carry);
      }
    });
  }
}
