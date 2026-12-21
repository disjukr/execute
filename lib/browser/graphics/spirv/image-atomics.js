// SPDX-License-Identifier: MIT
// A single-channel integer image can be copied to a storage buffer without
// changing its bits. Its header records the view extent and padded row
// stride in words. Use the same binding for loads, stores and atomic RMWs.
export function atomicImage(s,image,op,type,coord,value) {
  const {name,reflection}=image,t=s.type(image.type);
  const count=(t.dim===3?3:t.dim+1)+(t.arrayed && t.dim!==3?1:0);
  if (!t.storage || t.ms || count>3 || ![24,33].includes(t.format) || image.nonWritable)
    throw Error("Image atomics require a writable r32i or r32ui image");
  const {group,wgslBinding}=reflection;
  s.structs.set("atomicImage","struct AtomicImage { shape: vec4u, words: array<atomic<u32>>, }");
  const internal="atomicImage_"+group+"_"+wgslBinding;
  s.resources.set(name,{name,atomic:true,atomicImage:true,
    decl:"@group("+group+") @binding("+wgslBinding+") var<storage,read_write> "+name+": AtomicImage;",
    reflection:{...reflection,kind:"storage",internal,atomicImage:true}});
  const shape=name+".shape";
  if (op===104) {
    const dims=t.dim===3 && !t.arrayed?2:count;
    if (t.dim===3 && t.arrayed) return s.name(type)+"(vec3u("+shape+".xy,"+shape+".z/6u))";
    return s.name(type)+"("+shape+"."+"xyz".slice(0,dims)+")";
  }
  let index="u32("+coord+")";
  if (count>1) {
    const row=count===2?"u32("+coord+".y)":"u32("+coord+".y) + "+shape+".y * u32("+coord+".z)";
    index="u32("+coord+".x) + "+shape+".w * ("+row+")";
  }
  const expr=name+".words["+index+"]";
  if (op===60) return {type:s.type(type).element,expr,shared:name};
  if (op===98) return s.name(type)+"(bitcast<"+s.name(t.element)+">(atomicLoad(&"+expr+")),0,0,1)";
  if (op===99) return "atomicStore(&"+expr+",bitcast<u32>("+value+".x))";
  throw Error("Unsupported atomic image opcode "+op);
}
