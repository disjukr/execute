// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import {createHash} from "node:crypto";
import {spawnSync} from "node:child_process";
import test from "node:test";
import {PagedCpu,PageSpace} from "../../pulmu/runtime/js/paged.mjs";
import {PC,MXCSR,STOP,XMM,readFlags,writeFlags} from "../../pulmu/runtime/js/flat.mjs";
import {ReferenceCpu} from "../../pulmu/reference/bridge/cpu.mjs";
import {bridge} from "./pulmu-moonbit-fixtures.mjs";

const operations=["58","5c","59","5e","51"];
const instructions=[...operations.map(op=>"0f"+op+"c1"),...operations.map(op=>"660f"+op+"c1"),
  "0f2fc1","0f2ec1","660f2fc1","660f2ec1","f20f5ac1","660f5ac1"];
const controlWords=[0x1f80,0x1fa0,0x1f81,0x3f80,0x5f80,0x7f80,0x1fc0,0x9f80,0x9fe0];

function matrix(wide,compare) {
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
    input.writeUInt32LE(op);
    input.writeUInt32LE(ctrl,4);
    const put=(v,pos)=>wide?input.writeBigUInt64LE(v,pos):input.writeUInt32LE(Number(v),pos);
    for (let i=0;i<lanes;++i) {
      put(i===lane?a:two,8+i*width/8);
      put(i===lane?b:one,24+i*width/8);
    }
    packets.push(input);
  }
  if (compare) {
    const base=wide?12:10;
    for (const op of [base,base+1]) for (const [a,b] of values)
      for (const ctrl of [0x1f80,0x1f81,0x1f82,0x1fc0,0x9fc0]) add(op,ctrl,a,b,0);
  } else {
    for (let op=0;op<5;++op) for (const [a,b] of values)
      for (const ctrl of controlWords) for (let i=0;i<lanes;++i) add(op+(wide?5:0),ctrl,a,b,i);
  }
  return packets;
}

function narrowCases() {
  const min=0x3810000000000000n,max=0x47efffffe0000000n;
  const one=0x3ff0000000000000n,mid=one+0x10000000n;
  const edges=[0n,1n,0x000fffffffffffffn,0x3690000000000000n,0x36a0000000000000n,
    min-1n,min,min+1n,one,mid-1n,mid,mid+1n,mid+0x20000000n,
    max-1n,max,max+1n,0x47effffff0000000n,0x47f0000000000000n,
    0x7ff0000000000000n,0x7ff000007f800000n,0x7ff8123456789abcn];
  const packets=[];
  for (const op of [14,15]) for(const ctrl of [...controlWords,0x3fa0,0x5fa0,0x7fa0]) {
    for (const x of edges) for (const sign of [0n,1n<<63n]) {
      for (const high of op===14?[false]:[false,true]) {
        const input=Buffer.alloc(40,0xa5);
        input.writeUInt32LE(op);
        input.writeUInt32LE(ctrl,4);
        input.writeBigUInt64LE(high?mid:x|sign,24);
        input.writeBigUInt64LE(high?x|sign:0n,32);
        packets.push(input);
      }
    }
  }
  return packets;
}

// Hash the complete input stream followed by all native results.
// Regenerate on an x86-64 processor with fixtures/sse-native.c.
const targets=process.env.PULMU_FULL==="1"?["wasm-gc","wasm"]:["wasm-gc"];
const groups=[
  ["packed binary32",inputs(matrix(false,false),"9f230c0a30bdff402a206c6bb28152c6895ff23d1a0fd5cbe4f806f7fca84575")],
  ["packed binary64",inputs(matrix(true,false),"d73533d58cd14fb61759115112c1b8f0f2c628ddf3ec9d686902b4cb9d7e2417")],
  ["compare binary32",inputs(matrix(false,true),"4de1b19ee32699e583be302cff3e6d2e11a1a4da05b39e22d65872beaacd5c00")],
  ["compare binary64",inputs(matrix(true,true),"92b3b5b7563a3692cba2c4f849427461a0c249528ce365394f3c769a4724a006")],
  ["scalar and packed narrowing",inputs(narrowCases(),"fa23b64baa9f92612e186ae8fe6e772c287a217ae924526138550e9d71e2f02d")],
];
for (const target of targets) {
  const mod=bridge(target);
  for (const longMode of [false,true]) for (const tier of [-1,0,1,2,3]) {
    if (tier<0 && target!==targets[0]) continue;
    const label=(longMode?"AMD64":"i386")+" "+(tier<0?"reference":target+" Tier "+tier);
    test(label+" compare traps before changing any arithmetic flags",()=>{
      checkCompare(mod,tier,longMode);
    });
    for (const [format,group] of groups) test(label+" "+format+" matches native SSE results and MXCSR",()=>{
      runSse(mod,tier,longMode,group);
    });
  }
}

function inputs(packets,digest) {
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

function runSse(mod,tier,longMode,group) {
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
    const compare=op>=10 && op<=13;
    if (compare) writeFlags(f,0xad7n);
    values.set(sample.subarray(8));
    assert.equal(cpu.run(1n),1n);
    assert.equal(f[PC],pc+BigInt(instructions[op].length/2));
    assert.equal(f[STOP],0n);
    assert(values.subarray(16).equals(sample.subarray(24)));
    out.writeUInt32LE(Number(f[MXCSR]));
    if (compare) {
      assert(values.subarray(0,16).equals(sample.subarray(8,24)));
      out.writeUInt16LE(Number(readFlags(f)&0x8d5n),4);
    } else {
      out.set(values.subarray(0,16),4);
    }
    if (states) {
      const expected=states.subarray(20*i,20*i+20);
      if (!out.equals(expected)) assert.deepEqual(out,expected,"#"+i+" "+instructions[op]+" "+sample.toString("hex"));
    }
    hash.update(out);
  }
  assert.equal(hash.digest("hex"),digest);
  if (tier>0) assert.equal(cpu.counters().retired,BigInt(packets.length));
}

// A masked hardware run cannot test precise traps. Exercise them
// separately, including a sticky DE that was set before this compare.
function checkCompare(mod,tier,longMode) {
  const memory=new WebAssembly.Memory({initial:1n,maximum:1n,address:"i64",shared:true});
  const space=new PageSpace(mod,memory);
  const config={space,maximum:1n,longMode,lock:1024n,versionedLocks:true};
  const cpu=tier<0 ? new ReferenceCpu(config) : new PagedCpu(mod,{...config,tier});
  const pc=0x400000n,code=Buffer.from(memory.buffer,4096,4096);
  code.fill(0xcc);
  for (let op=10;op<=13;++op) code.write(instructions[op],16*op,"hex");
  space.map(pc,4096n,5);
  const f=cpu.frame,pristine=f.slice();
  for (let op=10;op<=13;++op) {
    const nan=op<12?0x7fc00001n:0x7ff8000000000001n;
    const start=pc+BigInt(16*op);
    const quiet=op%2===1;
    for (const [x,y,csr,result] of [
      [1n,0n,0x1e80n,null], [0n,1n,0x1e82n,null], [1n,0n,0x1ec0n,0x40n],
      [0n,0n,0x1e82n,0x40n], [nan,1n,0x1e00n,quiet?0x45n:null],
      [1n,nan,0x1e00n,quiet?0x45n:null], [nan-2n,1n,0x1e00n,null],
    ]) {
      f.set(pristine);
      f[PC]=start;
      f[MXCSR]=csr;
      writeFlags(f,0xad7n);
      f[XMM]=x;
      f[XMM+2]=y;
      assert.equal(cpu.run(1n),result===null?0n:1n);
      assert.equal(f[STOP],result===null?19n:0n);
      assert.equal(f[PC],result===null?start:start+BigInt(instructions[op].length/2));
      assert.equal(f[MXCSR],csr);
      assert.equal(readFlags(f)&0x8d5n,result??0x8d5n);
      assert.equal(f[XMM],x);
      assert.equal(f[XMM+2],y);
    }
  }
}
