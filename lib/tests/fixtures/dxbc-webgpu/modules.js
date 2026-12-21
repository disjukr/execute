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
