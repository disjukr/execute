// SPDX-License-Identifier: MIT
// Small independent SM4 modules. No application bytecode is distributed.
export function signature(elements) {
  const header=[elements.length,8], names=[];
  for (const [name,reg,width,system=0,type=3,start=0,index=0] of elements) {
    header.push(8+elements.length*24+names.length,index,system,type,reg,((1<<width)-1)<<start);
    names.push(...new TextEncoder().encode(name),0);
  }
  while (names.length%4) names.push(0);
  return [...header,...new Uint32Array(new Uint8Array(names).buffer)];
}
export function program(vertex,inputs,outputs,code,sm5=false) {
  const words=[0x43425844,0,0,0,0,1,0,3,0,0,0];
  for (const [i,[tag,data]] of [
    [0x4e475349,signature(inputs)],[0x4e47534f,signature(outputs)],
    [sm5 ? 0x58454853 : 0x52444853,[(vertex ? 0x10000 : 0) | (sm5 ? 0x50 : 0x40),code.length+2,...code]],
  ].entries()) {
    words[8+i]=words.length*4;
    words.push(tag,data.length*4,...data);
  }
  words[6]=words.length*4;
  return new Uint8Array(new Uint32Array(words).buffer);
}

// b6 holds four row indices for b2. Both neighbours have nonzero data.
// An out-of-range access must not see the next packed binding.
export function relativeProgram(address=0x10003a) {
  return program(false,[],[["SV_TARGET",0,4]],[
    0x04000059,0x208e46,6,1, 0x04000859,0x208e46,2,2, 0x04000059,0x208e46,9,1,
    0x03000065,0x1020f2,0, 0x02000068,1,
    0x06000036,0x1000f2,0,0x208e46,6,0,
    0x08000036,0x102012,0,0x6208e46,2,1,address,0,
    0x07000036,0x102022,0,0x4208e46,2,0x10000a,0,
    0x07000036,0x102042,0,0x4208e46,2,0x10001a,0,
    0x08000036,0x102082,0,0x6208e46,2,1,0x10002a,0,
    0x0100003e,
  ]);
}

// Red on odd samples, green on front faces. The sample mask selects
// exactly the even samples. Both depth and coverage use register -1.
export function sampleProgram(depth,coverage) {
  return program(false,[["SV_IsFrontFace",0,1,9,1],["SV_SampleIndex",1,1,10,1]],
    [["SV_TARGET",0,4],["SV_Depth",0xffffffff,1],["SV_Coverage",0xffffffff,1,0,1]],[
      0x04000863,0x101012,0,9, 0x04000863,0x101012,1,10,
      0x03000065,0x1020f2,0, 0x02000065,0xc001, 0x02000065,0xf000,
      0x02000068,1,
      0x07000001,0x100012,0,0x10100a,1,0x4001,1,
      0x05000056,0x102012,0,0x10000a,0,
      0x07000020,0x100012,0,0x10100a,0,0x4001,0xffffffff,
      0x09000037,0x102022,0,0x10000a,0,0x4001,0x3f800000,0x4001,0,
      0x08000036,0x1020c2,0,0x4002,0,0,0,0x3f800000,
      0x04000036,0xc001,0x4001,new Uint32Array(new Float32Array([depth]).buffer)[0],
      0x04000036,0xf001,0x4001,coverage,
      0x0100003e,
    ],true);
}
