// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import {createHash} from "node:crypto";
import {spawnSync} from "node:child_process";
import test from "node:test";
import {PagedCpu,PageSpace} from "../../pulmu/runtime/paged.mjs";
import {PC,MXCSR,STOP,XMM} from "../../pulmu/runtime/flat.mjs";
import {ReferenceCpu} from "./pulmu-reference.mjs";
import {bridge} from "./pulmu-moonbit-fixtures.mjs";

const operations=["58","5c","59","5e","51"];
const instructions=[...operations.map(op=>"0f"+op+"c1"),...operations.map(op=>"660f"+op+"c1")];
const controlWords=[0x1f80,0x1fa0,0x1f81,0x3f80,0x5f80,0x7f80,0x1fc0,0x9f80,0x9fe0];

function matrix(wide) {
  const width=wide?64:32, lanes=128/width;
  const sign=1n<<BigInt(width-1);
  const one=wide?0x3ff0000000000000n:0x3f800000n;
  const min=wide?0x0010000000000000n:0x00800000n;
  const two=one+min,three=two+(min>>1n),inf=one+two;
  const tiny=wide?0x2300000000000000n:0x10000000n;
  const quiet=inf+(min>>1n)+11n;
  const values=[[one,one],[one,three],[one+1n,one+1n],[one-1n,one+1n],
    [one,tiny],[tiny,one],[one,sign|one],[sign|one,one],[sign|one,sign|two],
    [0n,sign],[sign,0n],[0n,one],[sign,inf],[one,0n],[sign|one,0n],
    [min,one],[min,one-1n],[min,one+1n],[min+1n,two],[min+1n,min+1n],[min-1n,one],
    [1n,one],[one,1n],[1n,1n],[sign|1n,0n],[1n,inf],[inf-1n,two],
    [inf-1n,inf-1n],[inf,inf],[inf,0n],[one,inf],[inf+1n,one],[one,inf+2n],
    [quiet,one],[one,sign|quiet],[quiet,inf+3n],[inf+7n,sign|quiet],
    [min+1n,one-2n],[min+1n,one-3n],[min+2n,one-4n],[sign|min,one-1n],
    [sign|min,one+1n],[min,sign|(one-1n)],[sign|1n,sign|1n],[quiet,1n],
    [1n,quiet],[1n,inf+2n],[inf+2n,1n],[1n,sign],[sign|1n,sign],
    [sign|(min-1n),one],[one+1n,three],[one,min+1n],[min+1n,sign|one]];
  const packets=[];
  function add(op,ctrl,a,b,lane) {
    const input=Buffer.alloc(40);
    input.writeUInt32LE(op+(wide?5:0));
    input.writeUInt32LE(ctrl,4);
    const put=(v,pos)=>wide?input.writeBigUInt64LE(v,pos):input.writeUInt32LE(Number(v),pos);
    for (let i=0;i<lanes;++i) {
      put(i===lane?a:two,8+i*width/8);
      put(i===lane?b:one,24+i*width/8);
    }
    packets.push(input);
  }
  for (let op=0;op<5;++op) for (const [a,b] of values)
    for (const ctrl of controlWords) for (let i=0;i<lanes;++i) add(op,ctrl,a,b,i);
  return packets;
}

// Hash the complete input stream followed by all native results.
// Regenerate on an x86-64 processor with fixtures/sse-native.c.
const targets=process.env.PULMU_FULL==="1"?["wasm-gc","wasm"]:["wasm-gc"];
const groups=[
  ["binary32",inputs(false,"9f230c0a30bdff402a206c6bb28152c6895ff23d1a0fd5cbe4f806f7fca84575")],
  ["binary64",inputs(true,"d73533d58cd14fb61759115112c1b8f0f2c628ddf3ec9d686902b4cb9d7e2417")],
];
for (const target of targets) {
  const mod=bridge(target);
  for (const longMode of [false,true]) for (const tier of [-1,0,1,2,3]) {
    if (tier<0 && target!==targets[0]) continue;
    const label=(longMode?"AMD64":"i386")+" "+(tier<0?"reference":target+" Tier "+tier);
    for (const [format,group] of groups) test(label+" packed "+format+" matches native SSE lanes and MXCSR",()=>{
      runPacked(mod,tier,longMode,group);
    });
  }
}

function inputs(wide,digest) {
  const packets=matrix(wide);
  const input=Buffer.concat(packets);
  const exe=process.env.PULMU_SSE_ORACLE;
  let states;
  if (exe) {
    const {stdout,status,error,stderr}=spawnSync(exe,[],{input,windowsHide:true});
    assert.ifError(error);
    assert.equal(status,0,stderr.toString());
    assert.equal(stdout.length,packets.length*20);
    states=stdout;
    assert.equal(createHash("sha256").update(input).update(states).digest("hex"),digest);
  }
  return {packets,input,digest,states};
}

function runPacked(mod,tier,longMode,group) {
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const space=new PageSpace(mod,memory);
  const config={space,maximum:1n,longMode,lock:1024n,versionedLocks:true};
  const cpu=tier<0 ? new ReferenceCpu(config) : new PagedCpu(mod,{...config,tier,trace:true});
  const base=0x400000n, code=Buffer.from(memory.buffer,4096,4096);
  code.fill(0xcc);
  for (const [i,hex] of instructions.entries()) code.write(hex,16*i,"hex");
  space.map(base,4096n,5);
  const f=cpu.frame,pristine=f.slice();
  const values=Buffer.from(f.buffer,f.byteOffset+XMM*8,32);
  const out=Buffer.alloc(20);
  const {packets,input,digest,states}=group;
  const hash=createHash("sha256").update(input);
  for (const [i,sample] of packets.entries()) {
    const op=sample.readUInt32LE();
    const pc=base+BigInt(16*op);
    f.set(pristine);
    f[PC]=pc;
    f[MXCSR]=BigInt(sample.readUInt32LE(4));
    values.set(sample.subarray(8));
    assert.equal(cpu.run(1n),1n);
    assert.equal(f[PC],pc+BigInt(instructions[op].length/2));
    assert.equal(f[STOP],0n);
    assert(values.subarray(16).equals(sample.subarray(24)));
    out.writeUInt32LE(Number(f[MXCSR]));
    out.set(values.subarray(0,16),4);
    if (states) {
      const expected=states.subarray(20*i,20*i+20);
      if (!out.equals(expected)) assert.deepEqual(out,expected,"#"+i+" "+instructions[op]+" "+sample.toString("hex"));
    }
    hash.update(out);
  }
  assert.equal(hash.digest("hex"),digest);
  if (tier>0) assert.equal(cpu.counters().retired,BigInt(packets.length));
}
