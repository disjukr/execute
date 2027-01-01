// SPDX-License-Identifier: MIT
import {createHash} from "node:crypto";
import {spawnSync} from "node:child_process";
import {Compiler} from "../../pulmu/runtime/js/compiler.mjs";
import {PagedCpu, PageSpace} from "../../pulmu/runtime/js/paged.mjs";
import {ReferenceCpu} from "../../pulmu/reference/bridge/cpu.mjs";
import {PC, STOP, FAULT, FTW, FSW, FCW, ST, FIP, FOP, FDP, readFlags, writeFlags} from "../../pulmu/runtime/js/flat.mjs";
import assert from "node:assert/strict";
import test from "node:test";
import {bridge} from "./pulmu-moonbit-fixtures.mjs";

export const opcodes = {
  add: ["d8c1", "d803", "dc03", "de03", "da03", "dec1"],
  sub: ["d8e1", "d823", "dc23", "da23", "de23", "dee9", "d8e9", "d82b", "dc2b", "da2b", "de2b", "dee1"],
  mul: ["d8c9", "d80b", "dc0b", "de0b", "da0b", "dec9"],
  div: ["d8f1", "d833", "dc33", "de33", "da33", "def9", "d8f9", "d83b", "dc3b", "de3b", "da3b", "def1"],
  sqrt: ["d9fa"],
  cmp: ["d8d1", "d8d9", "ded9", "dde1", "dde9", "dae9", "dbf1", "dff1", "dbe9", "dfe9", "d813", "d81b", "dc13", "dc1b", "da13", "da1b", "de13", "de1b", "d9e4"],
  load: ["d903", "dd03", "db2b", "df03", "db03", "df2b", "d9c1", "d9e8", "d9e9", "d9ea", "d9eb", "d9ec", "d9ed", "d9ee"],
  store: ["d913", "d91b", "dd13", "dd1b", "db3b", "ddd1", "ddd9", "ddd8"],
  integer: ["df13", "df1b", "db13", "db1b", "df3b", "df0b", "db0b", "dd0b"],
  stack: ["d9c9", "d9f6", "d9f7", "ddc1", "d9e0", "d9e1", "d9e5", "d9fc", "d9d0"],
};
const base = 0x420000n;
const dataAddress = 0x5000n;
const cell = 128;

export function oracle(path,bytes) {
  const {status,stdout,stderr,error}=spawnSync(path,[],{input:bytes,maxBuffer:bytes.length+65536,windowsHide:true});
  assert.ifError(error);
  assert.equal(status,0,stderr?.toString());
  assert.equal(stdout.length,bytes.length);
  return stdout;
}

function tag(sig,high) {
  const e=high&32767;
  if (!e&&!sig) return 1;
  return !e || e===32767 || !(sig>>63n) ? 2 : 0;
}

export function inputCase(code, {values, count=values.length, top=0, cw=0x37f, flags=0, memory=0n}) {
  const data=Buffer.alloc(cell);
  data.writeUInt16LE(cw,0);
  data.writeUInt16LE((top<<11)|flags,4);
  let tags=0xffff;
  for (let i=0;i<8;i++) {
    const [sig,high]=values[i]??[0n,0];
    data.writeBigUInt64LE(sig,28+i*10);
    data.writeUInt16LE(high,36+i*10);
    if (i<count) tags^=(tag(sig,high)^3)<<(((top+i)&7)*2);
  }
  data.writeUInt16LE(tags,8);
  data.fill(0xd5,108,124);
  if(Buffer.isBuffer(memory))memory.copy(data,108,0,16);
  else data.writeBigUInt64LE(BigInt.asUintN(64,memory),108);
  data.write(code,124,2,"hex");
  return data;
}

export function setupX87(mod,tier,wide=false,opset=Object.values(opcodes).flat(),prefix="",prefixSteps=prefix.length/4) {
  const memory=new WebAssembly.Memory({initial:2n,maximum:2n,address:"i64",shared:true});
  const space=new PageSpace(mod,memory);
  const config={space,maximum:2n,versionedLocks:true,lock:1024n,lockMask:192n,longMode:wide};
  const code=Buffer.from(memory.buffer,4096,4096),data=Buffer.from(memory.buffer,12288,4096);
  code.fill(0xcc);
  const addr=new Map(),offset=prefix.length/2;
  for(const [i,name] of opset.entries()){
    const start=i*16;
    code.write(prefix+name,start,offset+2,"hex");
    // End a full-budget JIT block before the sentinel INT3.
    if (prefix) code.write("eb00",start+offset+2,2,"hex");
    addr.set(name,base+BigInt(start));
  }
  space.map(base,4096n,5);
  space.map(dataAddress,12288n,3);
  let install,metrics;
  if (prefix && tier>0) {
    // Install the same observed deoptimizing artifact used by a worker.
    const compiler=new Compiler(mod),starts=[...addr.values()].map(pc=>Number(pc-base));
    compiler.load(code,base,wide);
    const measure=compiler.measureNext();
    const wasm=compiler.compile([...addr.values()],2n,{tier,paged:true,relocate:true,
      deopt:true,shared:2,hints:new Uint32Array(starts.length)});
    const artifact={tier,starts,module:new WebAssembly.Module(wasm),deopt:true,metrics:measure(performance.now())};
    assert.equal(artifact.metrics.singleGroups,opset.length);
    assert.equal(artifact.metrics.singleSteps,opset.length*(1+prefixSteps));
    metrics=artifact.metrics;
    const pages={observe(code,mode,maximum,offer) {
      offer(artifact);
      return {publish(){},close(){}};
    }};
    install={tier:1,follow:"observed",warmup:1,deopt:true,pages};
  }
  const cpu=tier<0?new ReferenceCpu(config):new PagedCpu(mod,{...config,tier,trace:true,...install});
  const f=cpu.frame,pristine=f.slice();
  function prepare(sample) {
    const name=sample.toString("hex",124,126),pc=addr.get(name);
    f.set(pristine);
    f[PC]=pc;
    f[3]=dataAddress;
    f[FDP]=0x1234n;
    writeFlags(f,0x202n|BigInt(sample[126]&0xd5));
    f[FCW]=BigInt(sample.readUInt16LE(0));
    f[FSW]=BigInt(sample.readUInt16LE(4));
    f[FTW]=BigInt(sample.readUInt16LE(8));
    for (let i=0;i<8;i++) {
      f[ST+2*i]=sample.readBigUInt64LE(28+i*10);
      f[ST+2*i+1]=BigInt(sample.readUInt16LE(36+i*10));
    }
    data.set(sample.subarray(108,124));
    return {name,pc};
  }
  function run(sample) {
    const {name,pc}=prepare(sample);
    const count=prefix?BigInt(2+prefixSteps):1n,final=pc+BigInt(offset);
    const actual=cpu.run(count);
    assert.equal(actual,count,name+" "+String(f[PC])+" "+tier);
    assert.equal(f[PC],final+(prefix?4n:2n));
    if (name !== "d9d0") {
      assert.equal(f[FIP], final, name);
      assert.equal(f[FOP], BigInt(parseInt(name, 16) & 2047), name);
      assert.equal(f[FDP], sample[125] < 0xc0 ? dataAddress : 0x1234n, name);
    }
    const out=Buffer.from(sample);
    out.writeUInt16LE(Number(f[FCW]),0);
    out.writeUInt16LE(Number(f[FSW]),4);
    out.writeUInt16LE(Number(f[FTW]),8);
    for(let i=0;i<8;i++){
      out.writeBigUInt64LE(f[ST+2*i],28+i*10);
      out.writeUInt16LE(Number(f[ST+2*i+1]),36+i*10);
    }
    data.copy(out,108,0,16);
    const flags=readFlags(f);
    out[126]=Number(flags&0xffn);
    out[127]=Number((flags>>11n)&1n);
    return out;
  }
  return {run, prepare, cpu, code, data, space, metrics};
}

export function fields(buf) {
  const state={cw:buf.readUInt16LE(0).toString(16),sw:buf.readUInt16LE(4).toString(16),tw:buf.readUInt16LE(8).toString(16)};
  for (let i=0;i<8;i++)state["st"+i]=buf.toString("hex",28+10*i,38+10*i);
  state.memory=buf.toString("hex",108,124);
  if (comparesFlags(buf))
    state.eflags=(buf[126]&0xd5)+256*buf[127];
  return state;
}

// The integer bit is explicit. These pairs are the raw little-endian
// significand and sign/exponent, never converted through a JS Number.
const one = [1n << 63n, 0x3fff], three = [3n << 62n, 0x4000];
const half = [one[0], 0x3ffe], negative = [one[0], 0xbfff];
const zero = [0n, 0], minusZero = [0n, 0x8000], tiny = [1n, 0];
const inf = [one[0], 0x7fff], qnan = [three[0] + 1n, 0x7fff], snan = [one[0] + 1n, 0x7fff];

const groups = {
  stack: [[], [one], Array(8).fill(one)],
  exceptions: [[one, zero], [zero, zero], [inf, negative], [snan, zero], [one, three],
    [tiny, half], [half, tiny], [], [one], Array(8).fill(one)],
  numbers: [[one, three], [three, one], [zero, negative], [negative, one],
    [inf, negative], [qnan, three], [snan, zero], [negative, snan],
    [zero, minusZero], [tiny, half], [half, tiny]],
};

const controls = [0x7f, 0x27f, 0x37f].flatMap(pc => [pc, pc | 0x400, pc | 0x800, pc | 0xc00]);

// Inputs seen while running the offline TrackMania menu, plus values
// on either side of the single-precision and exponent-range guards.
// Memory codes are normalized to [BX] in the guest and the native helper.
function singleCases() {
  const packets = [];
  for (const [code, a, b = zero, memory = 0n] of [
    ["d8c9", [0x8ab29d0000000000n, 0x3fff], [0xfffe000000000000n, 0x400d]],
    ["d8c9", [0x91cb380000000000n, 0x3fff], [0xfffe000000000000n, 0x400d]],
    ["d803", one, zero, 0x3f3c1001n],
    ["d803", one, zero, 0x3efd3ffen],
    ["db03", zero, zero, 0xffffffc7n],
    ["d9fa", [0xae00000000000000n, 0x3ffa]],
    ["d9fa", [0x98c0000000000000n, 0x3ffa]],
    ["d8f1", [0xb000000000000000n, 0xc004], [0xff80000000000000n, 0x4007]],
    ["d8e1", negative, [one[0], 16257]],
    ["d8c1", [one[0], 16257], negative],
    ["d8f1", [one[0], 16257], [one[0], 16510]],
    ["d8c9", [one[0], 16510], three],
    ["d8c9", [one[0] + 1n, 0x3fff], three],
    ["d8c1", half, [one[0], 0x3fe5]],
    ["d8e9", zero, minusZero],
    ["da03", negative, zero, 0x1000001n],
  ]) {
    for (const cw of [0x7f, 0x5f, 0x27f, 0x47f, 0x87f, 0xc7f])
      packets.push(inputCase(code, {values:[a, b], memory, cw}));
  }
  return packets;
}

function specialCases() {
  const packets = [];
  const pseudo = [one[0], 0], unsupported = [1n, 16383], negativeTiny = [1n, 0x8000];
  const large = [three[0] + 6n, 0xffff], same = [qnan[0], 0xffff];
  for (const [code, a, b = one, memory = 0n] of [
    ["d903", one, one, 1n], ["dd03", one, one, 1n],
    ["d91b", [three[0], 0x3f80]], ["dd1b", [three[0], 0x3c00]],
    ["d8d1", tiny, qnan], ["d8d9", snan, pseudo], ["dfe9", qnan, tiny],
    ["d8c1", tiny, qnan], ["d8c1", unsupported, qnan], ["d8c1", snan, large],
    ["d8e1", qnan, large], ["d8c9", same, qnan], ["d8f1", pseudo, zero],
    ["d8f1", tiny, zero], ["d8f1", tiny, inf], ["d9fa", negativeTiny],
    ["d9fa", pseudo], ["d9fc", pseudo], ["d8d9", pseudo, tiny],
    ["d8c9", [one[0], 1], half], ["d8c9", [one[0], 32766], three],
  ]) {
    for (const cw of [0x37f, 0x340, 0x37d, 0x37b, 0x377, 0x36f])
      packets.push(inputCase(code, {values:[a, b], memory, cw, top:7}));
  }
  return packets;
}

// A power of two is representable only at the negative endpoint.
// Check the adjacent extended values, exact half steps, and both signs.
function boundariesCases() {
  const packets = [];
  for (const cw of [0x37f, 0x77f, 0xb7f, 0xf7f, 0x37e, 0x35f]) {
    for (const [power, codes] of [
      [15, ["df13", "df1b", "df0b"]],
      [31, ["db13", "db1b", "db0b"]],
      [63, ["df3b", "dd0b"]],
    ]) {
      const top = one[0], exponent = 16383 + power;
      for (const code of codes) {
        for (const sign of [0, 0x8000]) {
          for (const [sig, e] of [
            [top, exponent], [top + 1n, exponent], [2n * top - 1n, exponent - 1],
            [2n * top - (1n << BigInt(63 - power)), exponent - 1],
            [three[0], 16382], [one[0], 16382], [1n, 0], [0n, 0],
          ]) packets.push(inputCase(code, {values:[[sig, sign | e]], cw, top:6}));
        }
      }
    }
    for (const [code, bit] of [["d91b", 39n], ["dd1b", 10n]]) {
      for (const sign of [0, 0x8000]) {
        for (const delta of [-1n, 0n, 1n, 2n << bit]) {
          const sig = one[0] + (1n << bit) + delta;
          packets.push(inputCase(code, {values:[[sig, sign | 16383]], cw}));
        }
      }
    }
    for (const code of ["d8d9", "dbf1", "dfe9"]) {
      for (const values of [
        [minusZero, zero], [minusZero, negative], [negative, minusZero],
        [inf, inf], [negative, [one[0], 0xffff]], [snan, inf], [qnan, minusZero],
      ]) packets.push(inputCase(code, {values, cw, top:7}));
    }
  }
  return packets;
}
function matrix(group) {
  if (group === "boundaries") return boundariesCases();
  if (group === "special") return specialCases();
  if (group === "single") return singleCases();
  const packets = [];
  for (const code of Object.values(opcodes).flat()) {
    for (const [index, values] of groups[group].entries()) {
      for (const cw of group === "exceptions" ? [0x340, 0x37e, 0x37d, 0x37b, 0x36f, 0x35f] : controls) {
        packets.push(inputCase(code, {values, cw, top:(index + 2) % 8, memory:0x4008000040400003n}));
      }
    }
  }
  return packets;
}

// Normalize only architecturally comparable fields. FNSAVE uses the host
// instruction/data addresses and can omit the opcode. Check guest pointers
// separately, including register-only instructions preserving the last FDP.
// Keep even the popped slots: FXSAVE can still observe their contents.
function fingerprint(hash, record) {
  hash.update(record.subarray(0, 2));
  hash.update(record.subarray(4, 6));
  hash.update(record.subarray(8, 10));
  hash.update(record.subarray(28, 126));
  if (comparesFlags(record)) hash.update(Uint8Array.of(record[126] & 0xd5, record[127]));
}

function comparesFlags(record) {
  const code=record.readUInt16BE(124);
  return (code>=0xdac0&&code<=0xdadf)||(code>=0xdbc0&&code<=0xdbdf)||
    [0xdbf1,0xdbe9,0xdff1,0xdfe9].includes(code);
}

// EFLAGS comparisons leave C1 alone on real CPUs, except for stack
// underflow. Compare the ordinary x87 status forms independently.
function checkCompareC1(mod,tier,wide) {
  const integer=["dbf1","dff1","dbe9","dfe9"];
  const ops=[...integer,"d8d1","d8d9","ded9","dde1","dde9","dae9"];
  const vm=setupX87(mod,tier,wide,ops);
  const cases=[];
  for (const code of ops) for (const cw of [0x7f,0x37e,0x37d])
    for (const top of [0,7]) for (const c1 of [0,0x200])
      for (const values of [[one,three],[minusZero,zero],[qnan,one],[snan,one],[tiny,one],[one],[]]) {
        const input=inputCase(code,{values,cw,top,flags:0x4500|c1});
        cases.push({input,want:integer.includes(code) && values.length===2 ? c1 : 0});
      }
  const native=process.env.PULMU_X87_ORACLE;
  const states=native&&oracle(native,Buffer.concat(cases.map(c=>c.input)));
  for (const [i,{input,want}] of cases.entries()) {
    const actual=vm.run(input);
    assert.equal(actual.readUInt16LE(4)&0x200,want,input.toString("hex"));
    if (states) assert.deepEqual(fields(actual),fields(states.subarray(i*cell,(i+1)*cell)));
  }
  // In a fused expression C1 comes from the immediately preceding
  // instruction. Adding 3/4 ulp at PC24 rounds up. FCHS clears C1.
  for (const [prefix,prior,want] of [["d8c1",0,0x200],["d9e0",0x200,0]]) {
    const group=setupX87(mod,tier,wide,integer,prefix);
    for (const code of integer) {
      const input=inputCase(code,{values:[one,[three[0],0x3fe7]],cw:0x7f,top:7,flags:0x4520|prior});
      const actual=group.run(input);
      assert.equal(actual.readUInt16LE(4)&0x200,want,prefix+" "+code);
    }
  }
}

function checkTopRotation(mod,tier,wide) {
  const ops=["d9f6","d9f7"],vm=setupX87(mod,tier,wide,ops);
  const native=process.env.PULMU_X87_ORACLE;
  const inputs=[];
  for (const code of ops) for (let top=0;top<8;top++)
    for (const values of [[],[one,three],[zero,one,tiny,qnan,three,snan,negative,inf]])
      inputs.push(inputCase(code,{values,top,flags:0x4721}));
  const states=native&&oracle(native,Buffer.concat(inputs));
  for (const [i,input] of inputs.entries()) {
    const actual=vm.run(input);
    const delta=input[125]===0xf6 ? -1 : 1;
    const top=((input.readUInt16LE(4)>>11)+delta)&7;
    assert.equal(actual.readUInt16LE(4),(top<<11)|0x4521);
    assert.equal(actual.readUInt16LE(8),input.readUInt16LE(8));
    if (states) assert.deepEqual(fields(actual),fields(states.subarray(i*cell,(i+1)*cell)));
  }
}

// FMUL produces the smallest normal times (1 - 2^-64). At PC24 and
// PC53, rounding to nearest carries into range before the UE test.
// At PC64 the exact tiny product still needs a wrapped exponent.
// Also cover a denormal operand with and without the DE mask.
function tinyResults() {
  const high=1n<<63n,belowOne=[(high<<1n)-1n,0x3ffe];
  const packets=[];
  for (const pc of [0,0x200,0x300]) for (const rc of [0,0x400,0x800,0xc00])
    for (const sign of [0,0x8000]) for (const mask of [0x6f,0x4f,0x7f,0x6d]) {
      const control={cw:pc|rc|mask,flags:0x4500,top:7};
      const largestTiny=[high-1n,sign];
      packets.push(inputCase("d8c9",{...control,values:[[high,sign|1],belowOne]}));
      packets.push(inputCase("d8e1",{...control,values:[largestTiny,[0n,sign]]}));
      packets.push(inputCase("de23",{...control,values:[largestTiny],memory:0n}));
    }
  return packets;
}

function pushFaultCases() {
  const packets=[];
  for (const code of ["d9c0","d9c1","d9c3","d9c7","d9f4","d9f2","d9fb"]) {
    const src=code.startsWith("d9c") ? Number(code[3]) : 0;
    for (let top=0;top<8;top++) for (const cw of [0x37f,0x37e])
      for (const missing of [false,true]) for (const room of [false,true]) {
        // Leave the old bits in the holes so the tag, not the value,
        // determines whether the input exists and ST(7) is available.
        const values=[zero,three,negative,qnan,minusZero,one,tiny,one];
        const input=inputCase(code,{cw,top,values,flags:0x4700});
        let tags=input.readUInt16LE(8);
        if (missing) tags|=3<<(((top+src)&7)*2);
        if (room) tags|=3<<(((top+7)&7)*2);
        input.writeUInt16LE(tags,8);
        packets.push(input);
      }
  }
  return packets;
}

function trigPushCases() {
  const packets=[];
  for (const code of ["d9f2","d9fb"]) for (const cw of [0x37f,0x37e,0x35f])
    for (const top of [0,6,7]) for (const flags of [0,0x4700])
      for (const value of [zero,minusZero,half,one,inf,qnan,snan,[1n,2],[one[0],0x403e],[one[0],0xc040]])
        packets.push(inputCase(code,{values:[value],cw,top,flags}));
  return packets;
}

function trigTinyCases() {
  const packets=[];
  for (const code of ["d9fe","d9ff","d9f2","d9fb"])
    for (const cw of [0x37f,0x77f,0xb7f,0xf7f,0x36f,0x35f,0x37d])
      for (const sign of [0,0x8000]) for (const [sig,exp] of [
        tiny,[one[0]-1n,0],[one[0],1],[three[0],0x3fb9],[(1n<<64n)-1n,0x3fba],
      ]) packets.push(inputCase(code,{values:[[sig,exp|sign]],cw,top:7,flags:0x4700}));
  return packets;
}

// Include the extended approximation to pi/2, the adjacent inputs
// and large arguments for which the reduction constant is visible.
function angleCases() {
  const packets=[],p=0xc90fdaa22168c235n;
  for (const code of ["d9fe","d9ff","d9fb","d9f2"])
    for (const exp of [-68,-32,-1,0,1,23,52,62])
      for (const sig of [one[0],p-1n,p,p+1n,(1n<<64n)-1n])
        for (const sign of [0,0x8000]) for (const cw of [0x37f,0x77f,0xb7f,0xf7f])
          packets.push(inputCase(code,{values:[[sig,(exp+0x3fff)|sign]],cw,top:7,flags:0x4700}));
  return packets;
}

function checkAngles(mod,wide) {
  const cases=angleCases(),ops=["d9fe","d9ff","d9fb","d9f2","dd1b"];
  const [ref,...engines]=[-1,0,1,2,3].map(t=>setupX87(mod,t,wide,ops));
  const native=process.env.PULMU_X87_ORACLE;
  const states=native && oracle(native,Buffer.concat(cases));
  const hash=createHash("sha256");
  function checkNative(result,hardware,code,label) {
    // All these outputs are normal. Account for the explicit integer
    // bit when adjacent significands straddle a power of two.
    function rank(buf,pos) {
      return (BigInt(buf.readUInt16LE(pos+8))<<63n)+buf.readBigUInt64LE(pos);
    }
    const actual=fields(result),expected=fields(hardware);
    for (const i of code==="d9fb"?[0,1]:code==="d9f2"?[1]:[0]) {
      const pos=28+i*10;
      const diff=rank(result,pos)-rank(hardware,pos);
      assert(diff>=-1n && diff<=1n,label+" ST("+i+")");
      delete actual["st"+i];
      delete expected["st"+i];
    }
    // C1 describes the hardware approximation's last rounding step.
    assert.equal((result.readUInt16LE(4)^hardware.readUInt16LE(4))&~0x200,0,label);
    delete actual.sw;
    delete expected.sw;
    assert.deepEqual(actual,expected,label);
  }
  for (const [i,input] of cases.entries()) {
    const code=input.toString("hex",124,126),label="x87 angle "+code+" #"+i;
    const result=ref.run(input);
    if (states) checkNative(result,states.subarray(cell*i,cell*(i+1)),code,label);
    // Every tier must match the full 80-bit result and all status bits.
    for (const vm of engines) assert.deepEqual(fields(vm.run(input)),fields(result),label);
    // Native snapshot of each result popped into a nearest binary64.
    let store=Buffer.from(result);
    store.writeUInt16LE(0x37f);
    store.write("dd1b",124,2,"hex");
    for (let n=(code==="d9fb"||code==="d9f2"?2:1);n>0;n--) {
      store=ref.run(store);
      hash.update(store.subarray(108,116));
    }
  }
  assert.equal(hash.digest("hex"),"d5c0b1234636b46b42364719ac9f737a0090c2ba933096e17f51acfe3d84b6a5");
}

function scaleCases() {
  const packets=[];
  function integer(n) {
    const exp=31-Math.clz32(Math.abs(n));
    return [BigInt(Math.abs(n))<<BigInt(63-exp),(exp+0x3fff)|(n<0?0x8000:0)];
  }
  // For +/-1 the first biased result outside the exponent range
  // occurs at +40960 or -40959. Include both signs and all RCs.
  for (const rc of [0,0x400,0x800,0xc00]) for (const mask of [0x37f,0x367,0x340])
    for (const sign of [0,0x8000]) {
      const control={cw:rc|mask,top:3,flags:0x4700};
      for (const n of [-65536,-40959,-40958,-16383,16384,40959,40960,65536]) {
        packets.push(inputCase("d9fd",{...control,values:[[one[0],sign|0x3fff],integer(n)]}));
      }
      for (const m of [1n,one[0]-1n]) for (const y of [zero,half,tiny])
        packets.push(inputCase("d9fd",{...control,values:[[m,sign],y]}));
    }
  return packets;
}

function remainderCases() {
  const packets=[],min=[one[0],1],above=[one[0]+1n,1],large=[one[0]+3n,0x4041];
  // Distinguish a valid zero quotient, partial reduction, a wrapped
  // tiny result with nonzero quotient bits and a missing quotient.
  for (const code of ["d9f5","d9f8"]) for (const flags of [0,0x4700,0x500])
    for (const cw of [0x37f,0x36f,0x37d,0x37e,0x340,0x6f])
      for (const values of [
        [],[one],[one,three],[three,one],[large,three],[tiny,one],[tiny,inf],
        [min,above],[above,min],[tiny,zero],[inf,tiny],[qnan,one],[one,snan],
      ]) packets.push(inputCase(code,{values,cw,top:7,flags}));
  return packets;
}

function powerExceptionCases() {
  const packets=[];
  const two=[one[0],0x4000],minusTiny=[1n,0x8000],minusInf=[one[0],0xffff];
  for (const cw of [0x37f,0x37d,0x37e,0x37b,0x36f,0x35f,0x340,0x77f,0xb7f,0xf7f]) {
    const control={cw,flags:0x4700,top:7};
    for (const x of [one,negative,zero,minusZero,inf,minusInf])
      packets.push(inputCase("d9f0",{...control,values:[x]}));
    for (const x of [one,negative,half,two,zero,minusZero,minusTiny,minusInf])
      for (const y of [one,negative,three,zero,tiny,inf])
        packets.push(inputCase("d9f1",{...control,values:[x,y]}));
    packets.push(inputCase("d9f9",{...control,values:[minusInf,tiny]}));
  }
  return packets;
}

function tinyAngleCases() {
  const packets=[];
  for (const cw of [0x37f,0x77f,0xb7f,0xf7f,0x37d,0x36f,0x35f,0x340])
    for (const sign of [0,0x8000]) for (const [sig,exp] of [
      tiny,[one[0]-1n,0],[one[0],1],[three[0],0x3fff-41],[one[0],0x3fff-40],
    ]) packets.push(inputCase("d9f3",{values:[one,[sig,exp|sign]],cw,top:7,flags:0x4700}));
  // Near the smallest normal, rounding the full quotient instead of
  // keeping three guard bits can change both the tag and C1.
  const h=one[0];
  for (const cw of [0x37f,0x77f,0xb7f,0xf7f,0x76f,0xb6f,0x35f,0xb4f])
    for (const sign of [0,0x8000]) for (const exp of [1,0x3fff-41])
      for (const [x,y] of [[h+1n,h],[h+(1n<<40n),h+(1n<<40n)-1n],
        [2n*h-1n,h],[h+(h>>1n),h],[h,h+3n]])
        packets.push(inputCase("d9f3",{values:[[x,0x3fff],[y,exp|sign]],cw,top:7,flags:0x4700}));
  return packets;
}

function conditionalCases() {
  const moves=["dac0","dac1","dac9","dad1","dad9","dbc1","dbc9","dbd1","dbd9","dbdf"];
  const aliases=["d9d9","dcd1","dcd9","ddc9","ded1","dfc0","dfc1","dfc9","dfd1","dfd9","ddc1"];
  const packets=[];
  for (const code of [...moves,...aliases]) {
    for (const [index,values] of [
      [], [one], [one,negative], [zero,snan], [tiny,minusZero],
      [negative,three,zero,tiny,one,snan,negative,qnan], [three,half],
    ].entries()) {
      const top=(index+5)&7;
      for (const cw of [0x37f,0x37e]) {
        for (const flags of moves.includes(code)?[0,1,4,64,65,0xd5]:[0x95]) {
          const input=inputCase(code,{values,cw,top,flags:0x4700});
          // A hole at ST(0) with a populated ST(1).
          if (index===6) input.writeUInt16LE(input.readUInt16LE(8)|(3<<(2*top)),8);
          input[126]=flags;
          packets.push(input);
        }
      }
    }
  }
  return packets;
}

function extractAndDecimalCases() {
  const packets=[];
  const edge=1000000000000000000n<<4n;
  const boundary=[-17n,-16n,-9n,-8n,-7n,-1n,0n,1n].flatMap(delta=>
    [[edge+delta,0x403a],[edge+delta,0xc03a]]);
  const values=[one,negative,half,[one[0],0xbffe],tiny,zero,minusZero,three,inf,
    [one[0],0xffff],qnan,snan,[7n,0x4000],[one[0]-1n,0],[one[0],0],[one[0],0x7ffe],
    ...boundary];
  const stacks=[[],...values.map(v=>[v]),Array(8).fill(one),Array(8).fill(tiny)];
  for (const code of ["d9f4","df33"]) {
    for (const [i,values] of stacks.entries()) {
      for (const cw of [0x37f,0x77f,0xb7f,0xf7f,0x340,0x37e,0x35f]) {
        packets.push(inputCase(code,{values,cw,top:i&7,flags:0x4700}));
      }
    }
  }
  for (const digits of ["000000000000000000","010000000000000000",
    "987654321012345678","999999999999999999"]) {
    for (const sign of ["00","80","7f","ff"]) {
      const memory=Buffer.from(digits+sign,"hex");
      for (const values of [[],[one,three],Array(8).fill(negative)]) {
        for (const cw of [0x37f,0x340]) {
          packets.push(inputCase("df23",{values,cw,memory,top:6,flags:0x4700}));
        }
      }
    }
  }
  return packets;
}

function checkPackedAccess(mod,tier,wide) {
  for (const code of ["df23","df33"]) {
    const vm=setupX87(mod,tier,wide,[code]);
    const {cpu,space,data}=vm, f=cpu.frame;
    const input=inputCase(code,{values:[negative],top:6});
    const {pc}=vm.prepare(input);
    f[3]=dataAddress+4088n;
    const before=f.slice();
    data.fill(0x42,4088);
    assert.equal(cpu.run(1n),0n,code);
    for (const i of [PC,FTW,FSW,FCW,FIP,FOP,FDP,...Array.from({length:16},(_,j)=>ST+j)]) {
      assert.equal(f[i],before[i],code+" slot "+i);
    }
    assert.equal(data.readBigUInt64LE(4088),0x4242424242424242n);
    // Both halves must complete together when the missing page is mapped.
    space.map(dataAddress+4096n,16384n,3);
    const tail=Buffer.from(data.buffer,16384,2);
    if (code==="df23") {
      tail.set([0,0x80]);
      data.writeBigUInt64LE(1n,4088);
    }
    assert.equal(cpu.run(1n),1n,code);
    assert.equal(f[PC],pc+2n);
    assert.equal(f[FDP],dataAddress+4088n);
    assert.equal((f[FSW]>>11n)&7n,code==="df23"?5n:7n);
    if (code==="df23") {
      assert.equal(f[ST],negative[0]);
      assert.equal(f[ST+1],BigInt(negative[1]));
    } else {
      assert.equal(data.readBigUInt64LE(4088),1n);
      assert.equal(tail.readUInt16LE(0),0x8000);
    }
  }
  for (const code of ["dbe0","dbe1","dbe4"]) {
    const vm=setupX87(mod,tier,wide,[code]);
    const {pc}=vm.prepare(inputCase(code,{values:[one],cw:0x37e,flags:0x8081}));
    const f=vm.cpu.frame, before=f.slice();
    assert.equal(vm.cpu.run(1n),1n);
    assert.equal(f[PC],pc+2n);
    for (const i of [FTW,FSW,FCW,FIP,FOP,FDP,ST,ST+1]) assert.equal(f[i],before[i]);
  }
}

function checkStackOperations(mod,tier,wide,packets,digest) {
  const ops=[...new Set(packets.map(input=>input.toString("hex",124,126)))];
  const vm=setupX87(mod,tier,wide,ops);
  const native=process.env.PULMU_X87_ORACLE;
  const states=native&&oracle(native,Buffer.concat(packets));
  const hash=createHash("sha256");
  for (const [i,input] of packets.entries()) {
    const actual=vm.run(input);
    if (states) {
      const expected=states.subarray(i*cell,(i+1)*cell);
      assert.deepEqual(fields(actual),fields(expected),
        "stack register operation #"+i+" "+input.toString("hex"));
    }
    fingerprint(hash,actual);
  }
  assert.equal(hash.digest("hex"),digest);
  if (tier>0) assert.equal(vm.cpu.counters().retired,BigInt(packets.length));
}

function expectedCases(group) {
  const packets = matrix(group);
  const native = process.env.PULMU_X87_ORACLE;
  const states = native && oracle(native, Buffer.concat(packets));
  return {packets, states};
}

// Generated from x87-native.c, independently of the decoder and lifter.
// A native binary is optional. With it, pinpoint the first differing case
// instead of comparing only the aggregate of the frozen outputs.
const reference = {
  boundaries: "2f10549217e770e3ce9cd25cc38c434d494e68670921cd2bd8c7d15eaa2e0994",
  special: "c18b54346ef68999f33d34ddba9f88a4a0101f259c3f9ed0bc11bd9280925f52",
  single: "d4af5c477f9e45922713fc0bd52d2c8b4b1b54d9993f2c0b81c62af70c5c989b",
  stack: "d0f2467a9185007dc4523dd1efca6434c0407653692c69602c5389f89f0475a6",
  exceptions: "c341df94904096ef78b4cf3726fe70c4ce8c01c1f0e3907e280247df22d96942",
  numbers: "f0e90d03ab6fdeb1cba0fe1b3d4cf43e66a21366248d21c2383243123730f013",
};

function checkX87(mod, tier, wide) {
  const vm = setupX87(mod, tier, wide);
  let done = 0, observed = 0;
  for (const group of Object.keys(reference)) {
    const {packets, states} = expectedCases(group);
    const hash = createHash("sha256");
    for (const [i, input] of packets.entries()) {
      if (input.readUInt16BE(124) !== 0xd9d0) ++observed; // Exclude FNOP.
      const actual = vm.run(input);
      if (states) {
        const expected = states.subarray(i * cell, (i + 1) * cell);
        assert.deepEqual(fields(actual), fields(expected),
          group + " #" + i + " " + input.toString("hex"));
      }
      fingerprint(hash, actual);
    }
    assert.equal(hash.digest("hex"), reference[group], group);
    done += packets.length;
  }
  if (tier > 0) assert.equal(vm.cpu.counters().retired, BigInt(done));
  if (tier < 0) return;
  const stats = vm.cpu.x87();
  if (!WebAssembly.Module.exports(mod).some(e => e.name === "traceX87")) {
    assert.equal(stats, undefined);
    return;
  }
  const {operations, pairs, dropped} = stats;
  assert.equal(dropped, 0);
  for (const row of operations) {
    assert.equal(row.tier, tier);
    if (row.path) assert.equal(row.operands.length, 4);
  }
  const sum = rows => rows.reduce((total, row) => total + row.count, 0);
  assert.equal(sum(operations), observed);
  assert.equal(sum(pairs), observed - 1);
  assert(operations.some(r => r.opcode === 0xd900 && r.path === 1));
  assert(operations.some(r => r.opcode === 0xd8c1 && (r.status & 0x41) === 0x41));
}

// FCHS twice preserves either signed zero and every normal ST(0).
// Its C1 is overwritten by the last arithmetic instruction. This lets
// the native single-op oracle check the whole compiled expression,
// including results that are never rounded again by a memory store.
function expressionCases() {
  const cases=[],edges=[];
  const near=[0x8000010000000000n,0x3fff], low=[one[0],0x3f81];
  const fractions=[one,negative,near,[near[0],0xbfff],half,three,
    [three[0],0xc000],zero,minusZero,low,[one[0],0xbf81],
    [one[0],0x3fe7],[0xffffff0000000000n,0x407e]];
  for (const op of ["d8c1","d8e1","d8e9","d8c9","d8f1","d8f9","d9fa","dec1","dee1","dec9","def1"]) {
    for (const a of fractions) for (const b of op==="d9fa"?[one]:fractions) {
      // Keep ordinary inputs first within each instruction batch.
      const ordinary=v=>v[1]!==0 && (v[1]&32767)>0x3f81 && (v[1]&32767)<0x407e;
      const direct=ordinary(a) && ordinary(b) && (op!=="d9fa" || a[1]<0x8000);
      const top=(cases.length+edges.length)&7;
      (direct?cases:edges).push(inputCase(op,{values:[a,b],cw:0x7f,flags:0x4720,top}));
    }
  }
  return cases.concat(edges);
}

function checkExpressions(mod, tier, wide) {
  const packets=expressionCases();
  const ops=[...new Set(packets.map(p=>p.toString("hex",124,126)))];
  const vm=setupX87(mod,tier,wide,ops,"d9e0d9e0");
  const states=process.env.PULMU_X87_ORACLE && oracle(process.env.PULMU_X87_ORACLE,Buffer.concat(packets));
  // Exercise each opcode with ordinary and boundary inputs before
  // the next one. A repair on an earlier PC must not demote its peers.
  // Keep the native oracle and digest in their recorded packet order.
  const batches=new Map(ops.map(op=>[op,[]]));
  for (const [i,input] of packets.entries()) batches.get(input.toString("hex",124,126)).push(i);
  const outputs=[];
  const counter=tier===3 ? "precompiledRetired" : tier===2 ? "tier2Retired" : undefined;
  for (const [op,batch] of batches) {
    const before=counter && vm.cpu.counters()[counter];
    for (const i of batch) {
      const input=packets[i],actual=vm.run(input);
      if (states) assert.deepEqual(fields(actual),fields(states.subarray(i*cell,(i+1)*cell)),
        "expression #"+i+" "+input.toString("hex"));
      outputs[i]=actual;
    }
    if (counter) assert(vm.cpu.counters()[counter]>before, "lost Tier "+tier+" entry for "+op);
  }
  const hash=createHash("sha256");
  for (const actual of outputs) fingerprint(hash,actual);
  assert.equal(hash.digest("hex"),"b828ed0227b0f4e89d3295d734f61064537b6f36850b8a37f04f9026bd84b57e");
  const trace=tier>0 && vm.cpu.x87();
  if (trace) {
    const direct=trace.operations.filter(r=>r.path===13 && r.tier===tier);
    for (const op of ops)
      assert(direct.some(r=>r.opcode===parseInt(op,16) && r.count>=(op==="d9fa"?5:64)),
        "expected ordinary cases on compiled "+op);
  }
}

// Use the CPU's saved 80-bit image as the input to the next native
// operation. Move only the memory operand between packets. The guest
// keeps the whole expression in one module with its original addresses.
function nativeExpression(packets,stage) {
  const native=process.env.PULMU_X87_ORACLE;
  if(!native)return;
  let images=packets.map(p=>Buffer.from(p));
  function step(op,offset) {
    const batch=Buffer.concat(images);
    for(const [i,p] of packets.entries()) {
      const at=i*cell;
      p.copy(batch,at+108,108,124);
      p.copy(batch,at+108,108+offset,112+offset);
      batch.write(op??p.toString("hex",124,126),at+124,2,"hex");
    }
    const output=oracle(native,batch);
    images=packets.map((_,i)=>output.subarray(i*cell,(i+1)*cell));
  }
  step("d903",4);
  if(stage)step(stage,8);
  step(undefined,0);
  return images;
}

function checkBoundedExpressions(mod,wide) {
  const finite=0x7f7fffff,one=0x3f800000,normal=0x800000,negativeZero=0x80000000;
  const inputs=[
    [0x3f888000,0x3f3c1001,one],
    [one,one,0xbf800000],[0xbf800000,one,one],[one+1,one-1,0xbf800000],
    [0,negativeZero,negativeZero],[negativeZero,one,negativeZero],[negativeZero,negativeZero,0],
    // Just inside and outside the lower input exponent for products,
    // products used by a sum, and the two upper endpoints.
    [0x2981e911,0x413c30b8,0xc2200001],
    ...[0x20000000,0x25800000,0x26000000,0x5f000000,0x5f800000].flatMap(edge=>[-1,0,1].map(k=>[edge+k,edge+k,one])),
    [normal-1,one,normal],[normal,one,normal],[normal+1,one,normal],
    [normal,normal,0],[normal+negativeZero,normal,0],
    [normal,one-1,0],[normal+negativeZero,one-1,0],[normal,finite,one],
    [one,0,one],[one,negativeZero,one],[0,0,0],[finite,finite,finite],
    [finite,normal,one],[1,one,one],[0x7fc00011,one,0],[one,0x7f800001,one],
    [0x7f800000,0,one],[0xff800000,one,one],[one,0x7f800000,one],
    [0xc0000000,one,0],[0x40400000,0x40000000,one],
    [one+1,one-1,one,0x37f],[normal,one-1,one,0x47f],[one+1,one-1,one,0x7f,0],
  ];
  for(const [prefix,stage] of [["d94304"],["d94304d84b08","d80b"],
      ["d94304d87308","d833"],["d94304d9fa","d9fa"]]) {
    const ops=["d803","d823","d80b","d833"];
    const packets=ops.flatMap(op=>inputs.map(([a,b,c,cw=0x7f,flags=0x4720],i)=>{
      const memory=Buffer.alloc(16,0xd5);
      memory.writeUInt32LE(stage?c:b);
      memory.writeUInt32LE(a,4);
      memory.writeUInt32LE(b,8);
      return inputCase(op,{values:[],top:i&7,cw,flags,memory});
    }));
    const native=nativeExpression(packets,stage);
    const [reference,...all]=[-1,0,1,2,3].map(tier=>setupX87(mod,tier,wide,ops,prefix,stage?2:1));
    assert.equal(all[1].metrics.x87Proven,undefined);
    for(const vm of all.slice(2)) {
      assert(vm.metrics.x87BoundInputs>0,prefix);
      assert(vm.metrics.x87Proven>0,prefix);
      if(stage==="d833" || stage==="d9fa")assert(vm.metrics.x87Simple>=ops.length,prefix);
    }
    for(const [i,packet] of packets.entries()) {
      const label=prefix+"/"+packet.toString("hex",124,126)+"/"+i;
      const expected=fields(reference.run(packet));
      if(native)assert.deepEqual(expected,fields(native[i]),label+" native");
      for(const [tier,vm] of all.entries())
        assert.deepEqual(fields(vm.run(packet)),expected,label+" tier "+tier);
    }
    // Verify the ordinary run really exercised both optimizing tiers
    // before a short slice can replace any of their public entries.
    for(const tier of [2,3]) {
      const counts=all[tier].cpu.counters();
      assert((tier===2?counts.tier2Retired:counts.precompiledRetired)>0n,prefix);
    }
    const total=stage?4n:3n;
    for(const [i,packet] of packets.entries())for(let cut=0n;cut<=total;++cut) {
      const label=prefix+"/"+i+"/"+cut;
      for(const vm of [reference,...all])vm.prepare(packet);
      for(const n of [cut,total-cut]) {
        if(!n)continue;
        assert.equal(reference.cpu.run(n),n,label);
        const expected=reference.cpu.frame;
        for(const [tier,vm] of all.entries()) {
          assert.equal(vm.cpu.run(n),n,label+" tier "+tier);
          assert.deepEqual(vm.cpu.frame,expected,label+" frame "+tier);
          assert.deepEqual(vm.data.subarray(0,16),reference.data.subarray(0,16),label);
        }
      }
    }
  }
}

// The low bits of a hardware transcendental result depend on the
// processor. Check the architecturally visible store, TOP, tags and
// status against the actual CPU, and all 80 bits (also of the popped
// cells) against the uncached reference at both instruction boundaries.
function powerCases() {
  const packets=[];
  for (const op of ["d9f1","d9f9","d9f0"]) {
    for (let i=0;i<64;++i) {
      const m=one[0] | (BigInt((i+1)*0x139a79 & 0x7fffff)<<40n);
      const e=0x3ffe - (op==="d9f9"?3:i%11);
      const x=[m,e+(op!=="d9f1" && (i&2)?0x8000:0)];
      const y=[0xb333330000000000n,(i&4)?0xbffe:0x3ffe];
      packets.push(inputCase(op,{values:op==="d9f0"?[x]:[x,y],
        cw:((i&1)?0x37f:0x7f)|((i&24)<<7),top:i&7}));
    }
  }
  return packets;
}

function checkPowers(mod,wide) {
  const samples=powerCases();
  const native=process.env.PULMU_X87_ORACLE;
  let intermediate,stored;
  if(native) {
    intermediate=oracle(native,Buffer.concat(samples));
    const mid=Buffer.from(intermediate);
    for(let i=0;i<samples.length;++i) mid.write("d91b",cell*i+124,"hex");
    stored=oracle(native,mid);
  }
  const ops=["d9f1","d9f9","d9f0","d91b"];
  const [ref,...engines]=[-1,0,1,2,3].map(tier=>setupX87(mod,tier,wide,ops));
  const digest=createHash("sha256");
  function project(data) {
    return Buffer.concat([data.subarray(4,6),data.subarray(8,10),data.subarray(108,112)]);
  }
  function save(vm,packet) {
    const args=Buffer.from(packet);
    args.write("d91b",124,"hex");
    return vm.run(args);
  }
  for(const [i,input] of samples.entries()) {
    const result=ref.run(input),output=save(ref,result);
    if(stored) {
      const hardware=intermediate.subarray(i*cell,(i+1)*cell);
      // The hardware samples differ only in the last unit of the
      // significand and the rounding direction before FSTP.
      const diff=result.readBigUInt64LE(28)-hardware.readBigUInt64LE(28);
      assert(diff>=-1n && diff<=1n,"x87 power significand "+i);
      assert.equal(result.readUInt16LE(36),hardware.readUInt16LE(36));
      assert.equal(result.readUInt16LE(8),hardware.readUInt16LE(8));
      assert.equal((result.readUInt16LE(4)^hardware.readUInt16LE(4))&~0x200,0);
      assert.deepEqual(project(output),project(stored.subarray(i*cell,(i+1)*cell)),"x87 power store "+i);
    }
    digest.update(project(output));
    for(const vm of engines) {
      for(let repeat=0;repeat<2;++repeat) {
        const actual=vm.run(input);
        assert.deepEqual(fields(actual),fields(result));
        assert.deepEqual(fields(save(vm,actual)),fields(output));
      }
    }
  }
  assert.equal(digest.digest("hex"),"8194c7421d0e7c0d8d4fdaa0cd1165a751b0597fa38a225409e0e92d43f1ebf1");
}

// Run FCOM(P)/FCOMPP, FNSTSW AX, FSTP ST(i) as one guest block.
// FNSAVE after the hardware compare supplies both the expected AX
// and the input stack for the hardware copy. Keep the popped cells.
function comparisonCases() {
  const compares=[],stores=[];
  for (const code of ["d8d1","d8d9","d8da","ded9"]) {
    for (const store of ["ddd9","ddda","dddf"]) {
      for (const values of [
        [one,negative,three,half], [minusZero,zero,half], [three,one,minusZero],
        [half,three,negative,minusZero,one,zero,three,half],
      ]) {
        for (const cw of [0x7f,0x37f]) for(let top=0;top<8;++top) {
          const args={values,cw,top,flags:0x4720};
          compares.push(inputCase(code,args));
          stores.push(inputCase(store,args));
        }
      }
    }
  }
  return {compares,stores};
}

function comparisonResults(native,compares,stores) {
  const status=oracle(native,Buffer.concat(compares));
  for (const [i,store] of stores.entries()) store.copy(status,i*cell+124,124,126);
  return {status,copied:oracle(native,status)};
}

function checkComparisonCopies(mod,tier,wide) {
  const {compares,stores}=comparisonCases();
  const native=process.env.PULMU_X87_ORACLE;
  const expected=native && comparisonResults(native,compares,stores);
  const hash=createHash("sha256");
  let vm,compare;
  for(const [i,input] of stores.entries()) {
    const code=compares[i].toString("hex",124,126);
    if (code!==compare) {
      vm=setupX87(mod,tier,wide,["ddd9","ddda","dddf"],code+"dfe0");
      compare=code;
    }
    const actual=vm.run(input);
    if (tier>0) assert.equal(vm.cpu.transfers().x87Exits,0);
    const ax=Number(vm.cpu.frame[0]&0xffffn);
    if (expected) {
      const label="compare "+code+" #"+i+" "+input.toString("hex");
      assert.equal(ax,expected.status.readUInt16LE(i*cell+4),label);
      assert.deepEqual(fields(actual),fields(expected.copied.subarray(i*cell,(i+1)*cell)),label);
    }
    hash.update(Uint8Array.of(ax,ax>>8));
    fingerprint(hash,actual);
  }
  assert.equal(hash.digest("hex"),"a4366755511f50da2e2b5d4b5542479591f367c5f33425747adff1eba6b66346");
}

function constantCases() {
  const loads=[],stores=[];
  for (const constant of ["d9e9","d9ea","d9eb","d9ec","d9ed"]) {
    for (const store of ["d91b","dd1b"]) for (const cw of controls) for (let top=0; top<8; ++top) {
      const flags=(top&1)?0x4720:0;
      loads.push(inputCase(constant,{values:[negative,three],top,cw,flags}));
      stores.push(inputCase(store,{values:[negative,three],top,cw,flags}));
    }
  }
  return {loads,stores};
}

// FNSAVE after the load supplies the hardware input to FSTP. Both
// formats must retain the original extended value in the popped slot.
function constantResults(native,loads,stores) {
  const intermediate=oracle(native,Buffer.concat(loads));
  for (const [i,store] of stores.entries()) store.copy(intermediate,i*cell+124,124,126);
  return oracle(native,intermediate);
}

function checkConstantStores(mod,tier,wide) {
  const {loads,stores}=constantCases();
  const native=process.env.PULMU_X87_ORACLE;
  const states=native && constantResults(native,loads,stores);
  const hash=createHash("sha256");
  let vm,constant;
  for (const [i,store] of stores.entries()) {
    const code=loads[i].toString("hex",124,126);
    if (code!==constant) {
      vm=setupX87(mod,tier,wide,["d91b","dd1b"],code);
      constant=code;
    }
    const actual=vm.run(store);
    if (states) assert.deepEqual(fields(actual),fields(states.subarray(i*cell,(i+1)*cell)),
      "constant "+code+" #"+i+" "+store.toString("hex"));
    fingerprint(hash,actual);
    if (tier>0) assert.equal(vm.cpu.transfers().x87Exits,0);
  }
  assert.equal(hash.digest("hex"),"3a5b4f5414a4d96343a2c215cc7d01ea1d5bc344a180090855fb1f103f71ca0f");
}

function checkConstantEdges(mod,tier,wide) {
  const alias=dataAddress+8192n;
  const run=(cw,values,count,ptr=dataAddress,flags=0x4700)=>{
    // Every failing guard starts from an installed fast path. A
    // previous exception must not repair the next test's code.
    const vm=setupX87(mod,tier,wide,["dd1b"],"d9eb");
    const ref=setupX87(mod,-1,wide,["dd1b"],"d9eb");
    const input=inputCase("dd1b",{cw,values,top:5,flags});
    for (const m of [vm,ref]) {
      if (ptr>=alias) m.space.map(alias,4096n,3);
      m.prepare(input);
      m.cpu.frame[3]=ptr;
    }
    const label=[tier,wide,cw,values.length,count,ptr,flags].join("/");
    assert.equal(vm.cpu.run(count),ref.cpu.run(count),label);
    assert.deepEqual(vm.cpu.frame,ref.cpu.frame,label);
    assert.deepEqual(vm.data,ref.data,label);
    assert.deepEqual(vm.code,ref.code,label);
    return vm;
  };
  for (const count of [1n,2n,3n]) run(0x37f,[one],count);
  // Unmasked precision, no space to push and an already pending exception.
  run(0x35f,[negative],3n);
  run(0x37f,Array(8).fill(one),3n);
  run(0x37e,Array(8).fill(one),3n);
  run(0x37e,[three],3n,dataAddress,0x8081);
  // A missing second page must expose FLDPI and leave memory unchanged.
  const fault=run(0x37f,[three],3n,dataAddress+4092n);
  assert.equal(fault.cpu.frame[PC],base+2n);
  const vm=run(0x37f,[],3n,alias+128n);
  assert.equal(vm.code.readBigUInt64LE(128),0x400921fb54442d18n);
}

// A result-producing exception and a blocked input both stop at
// FWAIT. Check the same trap with a budget cut immediately before
// it, retry it, and clear it without re-executing the arithmetic.
function checkArithmeticWait(mod,tier,wide) {
  const min=[one[0],1],above=[one[0]+1n,1],wrapped=[one[0],0x5fc2];
  const cases=[
    ["d9fd",[one,[0xa000000000000000n,0x400e]],0x377,inf,0x3a28],
    ["d9f8",[above,min],0x36f,wrapped,0x3a10],
    ["d9f0",[one],0x35f,one,0x3820],
    ["d9f1",[[one[0],0x4000],three],0x35f,three,0x0020],
    ["d9f1",[negative,tiny],0x37c,negative,0x3801],
    ["d9f3",[one,tiny],0x36f,wrapped,0x0032],
    ["d9f2",[inf],0x37e,inf,0x3801],
  ];
  const ops=[...new Set(cases.map(row=>row[0]))];
  const vm=setupX87(mod,tier,wide,ops);
  // FWAIT, FNCLEX, FWAIT, JMP +0.
  for (let i=0;i<ops.length;i++) vm.code.write("9bdbe29beb00",16*i+2,"hex");
  const f=vm.cpu.frame;
  for (const [code,values,cw,result,sw] of cases) {
    let expected;
    for (const split of [false,true]) {
      const {pc}=vm.prepare(inputCase(code,{values,cw,top:7}));
      const label=code+" "+cw.toString(16)+" split="+split;
      if (split) assert.equal(vm.cpu.run(1n),1n,label);
      assert.equal(vm.cpu.run(split?1n:2n),split?0n:1n,label);
      assert.equal(f[STOP],21n,label);
      assert.equal(f[PC],pc+2n,label);
      assert.equal(f[FIP],pc,label);
      assert.equal(f[FSW],BigInt(sw|0x8080),label);
      assert.deepEqual([f[ST],f[ST+1]],[result[0],BigInt(result[1])],label);
      const saved=()=>[f[FIP],f[FOP],f[FCW],f[FTW],...f.subarray(ST,ST+16)];
      expected??=saved();
      assert.deepEqual(saved(),expected,label);
      assert.equal(vm.cpu.run(1n),0n,label);
      assert.equal(f[STOP],21n,label);
      assert.equal(f[PC],pc+2n,label);
      assert.equal(f[FSW],BigInt(sw|0x8080),label);
      f[PC]+=1n;
      assert.equal(vm.cpu.run(2n),2n,label);
      assert.equal(f[STOP],0n,label);
      assert.equal(f[PC],pc+6n,label);
      assert.equal(f[FSW],BigInt(sw&0x7f00),label);
      assert.deepEqual(saved(),expected,label);
    }
  }
}

// A pending exception stops a waiting instruction before touching memory.
// For a new unmasked conversion or stack error Pulmu suppresses the
// destination access. Precision alone still stores and may fault first.
// Core families differ on probing a suppressed write. Keep this order
// consistent with Pulmu's reference interpreter in both guest modes.
function checkStoreFaults(mod,tier,wide) {
  const stores=[
    ["db3b",10],["d913",4],["d91b",4],["dd13",8],["dd1b",8],
    ["df13",2],["df1b",2],["db13",4],["db1b",4],["df3b",8],
    ["df0b",2],["db0b",4],["dd0b",8],["df33",10],
  ];
  const vm=setupX87(mod,tier,wide,stores.map(([code])=>code));
  const {cpu,space,data}=vm,f=cpu.frame,next=dataAddress+4096n;
  const tail=Buffer.from(data.buffer,24576,16);
  const registers=()=>[f[PC],f[FCW],f[FSW],f[FTW],f[FIP],f[FOP],...f.subarray(ST,ST+16)];
  // FWAIT followed by a block terminator. The two pages are not contiguous.
  for (let i=0;i<stores.length;++i) vm.code.write("9beb00",i*16+2,"hex");
  for (const [code,width] of stores) {
    const cases=[
      [[one],0x37f,true],
      [[],0x37f,true],
      [[],0x37e,false],
    ];
    if (code!=="db3b") cases.push([[snan],0x37e,false]);
    if (code==="d91b" || code==="dd1b") {
      cases.push([[[one[0]+1n,0x3fff]],0x35f,true],
                 [[[one[0],0x7ffe]],0x377,false],[[tiny],0x36f,false]);
    }
    for (const [values,cw,write] of cases) {
      const packet=inputCase(code,{values,cw,top:7,memory:Buffer.alloc(16,0x5a)});
      const ordinary=vm.run(packet);
      const expected=registers();
      const pending=(f[FSW]&0x80n)!==0n;
      const label=code+" cw="+cw.toString(16)+" input="+packet.toString("hex",28,38);
      assert.equal(pending,cw!==0x37f,label);
      if (!write) assert.equal(ordinary.toString("hex",108,124),"5a".repeat(16),label);
      for (let prefix=1;prefix<width;++prefix) {
        const {pc}=vm.prepare(packet);
        const addr=next-BigInt(prefix);
        f[3]=addr;
        const before=registers(),dp=f[FDP];
        const head=data.subarray(4096-prefix);
        head.fill(0x5a);
        tail.fill(0x5a);
        const bytes=()=>Buffer.concat([head,tail],16);
        space.map(next,24576n,1);
        if (write) {
          for (const budget of [2n,1n]) {
            assert.equal(cpu.run(budget),0n,label);
            assert.deepEqual([f[STOP],f[FAULT],f[FDP]],[8n,next,dp],label);
            assert.deepEqual(registers(),before,label);
            assert.equal(bytes().toString("hex"),"5a".repeat(16),label);
          }
          space.map(next,24576n,3);
        }
        assert.equal(cpu.run(1n),1n,label);
        assert.deepEqual(registers(),expected,label);
        assert.equal(f[FDP],addr,label);
        assert.deepEqual(bytes(),ordinary.subarray(108,124),label);
        if (pending) {
          // The next instruction waits, but must not duplicate the store.
          assert.equal(cpu.run(1n),0n,label);
          assert.deepEqual([f[STOP],f[PC]],[21n,pc+2n],label);
          assert.deepEqual(registers(),expected,label);
          assert.deepEqual(bytes(),ordinary.subarray(108,124),label);
          // Retry the store itself with a pending exception and no permission.
          space.map(next,24576n,1);
          f[PC]=pc;
          const retry=registers();
          assert.equal(cpu.run(1n),0n,label);
          assert.deepEqual([f[STOP],f[FDP]],[21n,addr],label);
          assert.deepEqual(registers(),retry,label);
          assert.deepEqual(bytes(),ordinary.subarray(108,124),label);
        }
      }
    }
  }
}

function checkDeferredStore(mod, tier, wide) {
  const vm = setupX87(mod, tier, wide, ["d91b"]);
  // FSTP [BX], FWAIT, FXSAVE [BX+256], FNSTENV [BX+768].
  // Resume after FWAIT as an exception handler inspecting both images.
  vm.code.write("9b0fae8300010000d9b300030000", 2, "hex");
  const input = inputCase("d91b", {values:[snan], cw:0x37e, memory:0x12345678n});
  const out = vm.run(input);
  assert.equal(out.readUInt32LE(108), 0x12345678);
  assert.equal(out.readUInt16LE(4), 0x8081);
  assert.equal(out.readUInt16LE(8), 0xfffe);
  assert.deepEqual(out.subarray(28, 108), input.subarray(28, 108));
  const frame = vm.cpu.frame;
  assert.equal(vm.cpu.run(1n), 0n);
  assert.equal(frame[STOP], 21n);
  assert.equal(frame[PC], base + 2n);
  frame[PC] += 1n;
  assert.equal(vm.cpu.run(2n), 2n);
  const fx = vm.data.subarray(256), env = vm.data.subarray(768);
  for (const [buffer, sw, opcode, ip, dp] of [[fx, 2, 6, 8, 16], [env, 4, 18, 12, 20]]) {
    assert.equal(buffer.readUInt16LE(0), 0x37e);
    assert.equal(buffer.readUInt16LE(sw), 0x8081);
    assert.equal(buffer.readUInt16LE(opcode), 0x11b);
    assert.equal(buffer.readUInt32LE(ip), Number(base));
    assert.equal(buffer.readUInt32LE(dp), Number(dataAddress));
  }
  assert.equal(fx[4], 1);
  assert.deepEqual(fx.subarray(32, 42), input.subarray(28, 38));
  assert.equal(env.readUInt16LE(8), 0xfffe);
  assert.equal(frame[FCW], 0x37fn);
}

if (import.meta.main) {
  const mod = bridge("wasm-gc");
  for (const wide of [true, false]) {
    test((wide ? "AMD64 " : "i386 ") + "x87 arithmetic input bounds and native snapshots", () => {
      checkBoundedExpressions(mod,wide);
    });
    test((wide ? "AMD64 " : "i386 ") + "x87 trigonometric reduction and native binary64 stores", () => {
      checkAngles(mod,wide);
    });
    test((wide ? "AMD64 " : "i386 ") + "x87 power results and hardware stores", () => {
      checkPowers(mod,wide);
    });
    for (const tier of [-1, 0, 1, 2, 3]) {
      const variant = tier < 0 ? "reference" : "Tier " + tier;
      test((wide ? "AMD64 " : "i386 ") + variant + " x87 C1 across EFLAGS comparisons and underflow", () => {
        checkCompareC1(mod,tier,wide);
      });
      test((wide ? "AMD64 " : "i386 ") + variant + " x87 C1 and TOP after FINCSTP and FDECSTP", () => {
        checkTopRotation(mod,tier,wide);
      });
      test((wide ? "AMD64 " : "i386 ") + variant + " x87 underflow after precision rounding", () => {
        checkStackOperations(mod,tier,wide,tinyResults(),
          "724b1fa4a58c39766384891534cdbd51baa02bcf022ca415371f7811fd8076c1");
      });
      test((wide ? "AMD64 " : "i386 ") + variant + " x87 missing operands and occupied push slots", () => {
        checkStackOperations(mod,tier,wide,pushFaultCases(),
          "87bd4adc95a483936a8353c876fed948803382746f8a77e55595a3c26664cdf5");
      });
      test((wide ? "AMD64 " : "i386 ") + variant + " x87 FPTAN and FSINCOS status and exceptional outputs", () => {
        checkStackOperations(mod,tier,wide,trigPushCases(),
          "44240d3619a282bd23f2b9c7d7895613e603451f683fbd33c5c12e0d6632d2cb");
      });
      test((wide ? "AMD64 " : "i386 ") + variant + " x87 tiny trigonometric inputs under every rounding mode", () => {
        checkStackOperations(mod,tier,wide,trigTinyCases(),
          "564a008ae95a63cfd40319de503954cae8ba041c185412b6d02971bf0db031c5");
      });
      test((wide ? "AMD64 " : "i386 ") + variant + " x87 FSCALE massive range exceptions and signed zero", () => {
        checkStackOperations(mod,tier,wide,scaleCases(),
          "fab9edca363809168aa59f7724ab336294fea590975a76361d7bdef8fa184772");
      });
      test((wide ? "AMD64 " : "i386 ") + variant + " x87 FPREM and FPREM1 quotient bits and tiny results", () => {
        checkStackOperations(mod,tier,wide,remainderCases(),
          "3e3579d5bdd29438a1241a2ef7b18e6660906c2500dceaf2b551d56fe57d69c1");
      });
      test((wide ? "AMD64 " : "i386 ") + variant + " x87 F2XM1 endpoints and FYL2X powers and exception priority", () => {
        checkStackOperations(mod,tier,wide,powerExceptionCases(),
          "78bc2761b73251de55ef0ba67f5d210bfa833a952f58d7ee6e263b1d31aa707b");
      });
      test((wide ? "AMD64 " : "i386 ") + variant + " x87 FPATAN underflow at tiny quotients", () => {
        checkStackOperations(mod,tier,wide,tinyAngleCases(),
          "2c07a390880583f0f561603a43fbde6e6b0704720a39b72764a788db79db15f4");
      });
      test((wide ? "AMD64 " : "i386 ") + variant + " x87 conditional moves and stack aliases", () => {
        checkStackOperations(mod,tier,wide,conditionalCases(),
          "1fd9365059852ddf904a797f48847c0e8386ec2d77bad87e44eb9ec223b7c703");
      });
      test((wide ? "AMD64 " : "i386 ") + variant + " x87 extraction and packed decimal", () => {
        checkStackOperations(mod,tier,wide,extractAndDecimalCases(),
          "09cdcabf87d246e7b668faf197b41947fdfbda3bd0f767f148e152b2aed44e75");
        checkPackedAccess(mod,tier,wide);
      });
      test((wide ? "AMD64 " : "i386 ") + variant + " x87 compare status before copying and popping", () => {
        checkComparisonCopies(mod,tier,wide);
      });
      test((wide ? "AMD64 " : "i386 ") + variant + " x87 split store permissions and deferred exceptions", () => {
        checkStoreFaults(mod,tier,wide);
      });
      test((wide ? "AMD64 " : "i386 ") + variant + " x87 arithmetic, FWAIT retry and FNCLEX recovery", () => {
        checkArithmeticWait(mod,tier,wide);
      });
      test((wide ? "AMD64 " : "i386 ") + variant + " x87 matches native 80-bit snapshots", () => {
        checkConstantStores(mod, tier, wide);
        if (tier>0) checkConstantEdges(mod,tier,wide);
        checkDeferredStore(mod, tier, wide);
        checkX87(mod, tier, wide);
        checkExpressions(mod, tier, wide);
      });
    }
  }
}
