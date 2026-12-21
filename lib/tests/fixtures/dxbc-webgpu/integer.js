// SPDX-License-Identifier: MIT
import {program} from "./modules.js";

// Each row is one DXBC instruction on four lanes. The constants are plain
// 32-bit words. A GPU readback compares the result including sign bits, masks
// and NaN payloads, without a normalized color format or float comparison.
const asBits = values => Array.from(new Uint32Array(new Float32Array(values).buffer));
const a = [0,1,0xffffffff,0x80000000], b = [3,0,2,0x80000000];
const f = asBits([-2.75,0.25,2.75,2**32]);
const cases = [
  ["ftoi",27,[f],[-2,0,2,0x7fffffff]],
  ["ftou",28,[f],[0,0,2,0xffffffff]],
  ["imad",35,[a,b,a],[0,1,-3,0x80000000]],
  ["imax",36,[a,b],[3,1,2,0x80000000]],
  ["imin",37,[a,b],[0,0,-1,0x80000000]],
  ["imul",38,[a,b],[0,0,-1,0x40000000],[0,0,-2,0]],
  ["ineg",40,[a],[0,-1,1,0x80000000]],
  ["ishl",41,[a,[31,32,34,0]],[0,1,-4,0x80000000]],
  ["ishr",42,[a,[31,32,34,24]],[0,1,-1,-128]],
  ["not",59,[a],[-1,-2,0,0x7fffffff]],
  ["udiv",78,[a,b],[0,-1,0x7fffffff,1],[0,-1,1,0]],
  ["ult",79,[a,b],[-1,0,0,0]],
  ["uge",80,[a,b],[0,-1,-1,-1]],
  ["umul",81,[a,b],[0,0,1,0x40000000],[0,0,-2,0]],
  ["umad",82,[a,b,b],[3,0,0,0x80000000]],
  ["umax",83,[a,b],[3,1,-1,0x80000000]],
  ["umin",84,[a,b],[0,0,2,0x80000000]],
  ["ushr",85,[a,[31,32,34,24]],[0,1,0x3fffffff,128]],
  ["utof",86,[a],asBits([0,1,2**32,2**31])],
  ["rcp",129,[asBits([2,-4,0.25,0.5])],asBits([0.5,-0.25,4,2])],
  ["f32tof16",130,[asBits([1,-2,0.5,65504])],[0x3c00,0xc000,0x3800,0x7bff]],
  ["f16tof32",131,[[0x3c00,0xc000,0x3800,0xffff7bff]],asBits([1,-2,0.5,65504])],
  ["countbits",134,[a],[0,1,32,1]],
  ["firstbit_hi",135,[a],[-1,31,0,0]],
  ["firstbit_lo",136,[a],[-1,0,0,31]],
  ["firstbit_shi",137,[a],[-1,31,-1,1]],
  ["ubfe",138,[[0,4,8,36],[0,4,31,33],[-1,0x123,-1,0x15]],[0,2,1,10]],
  ["ibfe",139,[[0,4,8,36],[0,4,31,33],[-1,0x1e3,-1,0x15]],[0,-2,-1,-6]],
  ["bfi",140,[[0,4,8,36],[0,4,31,33],[-1,0x123,-1,0x15],a],[0,0x31,-1,0x8000000a]],
  ["bfrev",141,[a],[0,0x80000000,-1,1]],
  ["swapc",142,[a,b,[1,2,3,4]],[3,2,3,4],[1,0,2,0x80000000]],
];

export function* integerPrograms() {
  for (const [name,op,args,...expected] of cases) {
    const outputs=expected.map((_,i)=>["SV_TARGET",i,4,0,1,0,i]);
    const code=outputs.flatMap((_,i)=>[0x03000065,0x1020f2,i]);
    // Reuse the sources as destinations, including both halves of paired
    // operations, to detect an early store that changes the second result.
    code.push(0x02000068,args.length);
    args.forEach((words,i)=>code.push(0x08000036,0x1000f2,i,0x4002,...words));
    const operands=[...outputs.flatMap((_,i)=>[0x1000f2,i]),...args.flatMap((_,i)=>[0x100e46,i])];
    code.push((1+operands.length)<<24|op,...operands);
    outputs.forEach((_,i)=>code.push(0x05000036,0x1020f2,i,0x100e46,i));
    code.push(0x0100003e);
    yield {name,bytes:program(false,[],outputs,code,true),expected:expected.map(row=>row.map(n=>n>>>0))};
  }
}
