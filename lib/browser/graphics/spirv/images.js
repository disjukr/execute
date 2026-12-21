// SPDX-License-Identifier: MIT
import {sampleByLoad,samplingState} from "./sample.js";
import {texelAccess} from "./texels.js";
import {atomicImage} from "./image-atomics.js";
// SPIR-V ImageFormat number to GPUTextureFormat.
const formats=("? rgba32float rgba16float r32float rgba8unorm rgba8snorm rg32float rg16float ? r16float "+
  "rgba16unorm rgb10a2unorm rg16unorm rg8unorm r16unorm r8unorm rgba16snorm rg16snorm rg8snorm "+
  "r16snorm r8snorm rgba32sint rgba16sint rgba8sint r32sint rg32sint rg16sint rg8sint r16sint r8sint "+
  "rgba32uint rgba16uint rgba8uint r32uint rgb10a2uint rg32uint rg16uint rg8uint r16uint r8uint").split(" ");

function texture(s,obj,t,compare,write) {
  const dim=["1d","2d","3d","cube",null,null,"2d"][t.dim];
  if (!dim) throw Error("Unsupported image dimension "+t.dim);
  // Cube storage coordinates select a face in the last component. Vulkan
  // already counts faces rather than cubes for imageLoad and imageStore.
  const viewDimension=t.dim===3 && t.storage?"2d-array":dim+(t.arrayed?"-array":"");
  const suffix=viewDimension.replace("-","_");
  const element=s.name(t.element);
  // A NonWritable storage image is only read by integer texel coordinates
  // at its bound mip. A textureLoad through a sampled view has that exact
  // behavior and leaves the storage texture slots for writable images.
  if (write && obj.nonWritable) throw Error("Write to NonWritable image");
  if (t.storage && t.dim!==6 && !obj.nonWritable) {
    const {set,binding}=obj.reflection;
    const format=t.format ? formats[t.format] : s.opts.storageFormats?.[set+"."+binding] ??
      ({f32:"rgba8unorm",u32:"rgba32uint",i32:"rgba32sint"})[element];
    if (!format || format==="?") throw Error("Unsupported storage image format "+t.format);
    const prev=s.resources.get(obj.name);
    const old=prev?.reflection.access;
    const access=old && old!==(write?"write-only":"read-only") ? "read-write" : write?"write-only":"read-only";
    const qualifier=access==="read-write" ? "read_write" : write?"write":"read";
    if (old && old!==access) s.resources.delete(obj.name);
    return s.declare(obj,"storage-texture","var $: texture_storage_"+suffix+"<"+format+", "+qualifier+">",
      {viewDimension,format,access});
  }
  if (compare && t.depth!==1 && !s.depth.has(obj.name)) {
    s.depth.add(obj.name);
    s.resources.delete(obj.name);
  }
  const depth=t.depth===1 || s.depth.has(obj.name);
  const sampleType=depth ? "depth" : ({f32:"float",i32:"sint",u32:"uint"})[element];
  const type="texture_"+(depth?"depth_":"")+(t.ms?"multisampled_":"")+suffix+(depth?"":"<"+element+">");
  return s.declare(obj,"texture","var $: "+type,{viewDimension,sampleType,multisampled:t.ms});
}

function sampler(s,obj,compare,depth) {
  if (!obj) throw Error("Missing image sampler");
  const nonFiltering=depth && !compare || s.resources.get(obj.name)?.reflection.nonFiltering;
  return s.declare(obj,compare?"comparison-sampler":"sampler","var $: sampler"+(compare?"_comparison":""),
    nonFiltering ? {nonFiltering:true} : {});
}

export function imageExpression(s,op,type,args,object,ref) {
  const {image}=object;
  const t=s.type(image.type);
  const compare=[89,90,93,94,97].includes(op);
  const project=op>=91 && op<=94;
  const gather=op===96 || op===97;
  if (t.dim===5) return texelAccess(s,image,op,type,ref(args[1]),op===99?ref(args[2]):undefined);
  if (s.atomic.has(image.name))
    return atomicImage(s,image,op,type,ref(args[1]),op===99?ref(args[2]):undefined);
  const tex=texture(s,image,t,compare,op===99);
  const depth=t.depth===1 || s.depth.has(image.name);
  const fetch=op===95 || op===98 || op===99;
  const storage=t.storage && t.dim!==6 && !image.nonWritable;
  if (op===103 || op===104) {
    const size="textureDimensions("+tex+(op===103?", "+ref(args[1]):"")+")";
    const layers=t.arrayed?"textureNumLayers("+tex+")"+(t.dim===3 && t.storage?" / 6u":""):undefined;
    return s.name(type)+"("+(layers?"vec"+s.type(type).count+"u("+size+", "+layers+")":size)+")";
  }
  if (op===106 || op===107)
    return s.name(type)+"("+(op===106?"textureNumLevels":"textureNumSamples")+"("+tex+"))";
  const cubeFaces=t.dim===3 && t.storage;
  const dimensions=cubeFaces?2:[1,2,3,3,2,1,2][t.dim];
  let xy=ref(args[1]);
  if (t.dim===6) {
    // Vulkan subpass inputs are bound as sampled attachments by the host.
    const pos=[...s.globals.values()].find(g=>s.dec(g.id,11)===15);
    xy=pos ? "vec2i("+s.global(pos.id).expr+".xy)" : "vec2i(inputPosition.xy)";
    if (!pos) s.subpassPosition=true;
  }
  const n=s.type(s.defs.get(args[1])).count??1;
  const layer=t.arrayed || cubeFaces ? xy+"[" + dimensions + "]" : undefined;
  const q=project ? xy+"["+(n-1)+"]" : undefined;
  if (n>dimensions) xy+="."+"xyzw".slice(0,dimensions);
  if (q) xy="("+xy+" / "+q+")";
  if (op===105) {
    // LOD from the largest normalized texture-space gradient.
    const size="vec"+dimensions+"f(textureDimensions("+tex+"))";
    const dx="dpdx("+xy+") * "+size,dy="dpdy("+xy+") * "+size;
    const level="log2(max(length("+dx+"), length("+dy+")))";
    return "vec2f(clamp("+level+",0.0,f32(textureNumLevels("+tex+") - 1u)), "+level+")";
  }
  const params=[tex];
  const manual=!fetch && t.dim<=2 && samplingState(s,object.sampler,
    !gather && !compare && (s.type(t.element).kind==="int" || depth && t.dim===1));
  if (!fetch && !manual) {
    if (gather && !compare) params.unshift(ref(args[2]));
    params.push(sampler(s,object.sampler,compare,depth));
  }
  params.push(xy);
  if (layer) params.push("i32("+layer+")");
  const reference=compare ? (q?"("+ref(args[2])+" / "+q+")":ref(args[2])) : undefined;
  if (compare) params.push(reference);
  if (op===99) params.push(ref(args[2]));
  let at=compare || gather || op===99 ? 3 : 2;
  const mask=args[at++]??0;
  const bias=mask&1 ? ref(args[at++]) : undefined;
  const lod=mask&2 ? ref(args[at++]) : undefined;
  const grad=mask&4 ? [ref(args[at++]),ref(args[at++])] : undefined;
  const offset=mask&24 ? ref(args[at++]) : undefined;
  const sample=mask&64 ? ref(args[at++]) : undefined;
  if (mask&~(1|2|4|8|16|64|0x1000|0x2000|0x4000)) throw Error("Unsupported Image Operands 0x"+mask.toString(16));
  if (manual) {
    const value=sampleByLoad(s,t,tex,object.sampler,manual,{xy,layer,depth,grad,bias,lod,offset,reference,gather,
      component:gather && !compare ? ref(args[2]) : undefined});
    return !gather && depth && s.type(type).kind==="vector" ? s.name(type)+"("+value+", 0.0, 0.0, 1.0)" : value;
  }
  let fn;
  if (fetch) {
    fn=op===99?"textureStore":"textureLoad";
    if (!storage) params.push(t.ms?sample??"0":lod??"0");
    if (offset) params[1]="("+xy+" + "+offset+")";
  } else {
    if (gather) fn=compare?"textureGatherCompare":"textureGather";
    else if (compare) fn=lod!==undefined?"textureSampleCompareLevel":"textureSampleCompare";
    else if (grad) { fn="textureSampleGrad"; params.push(...grad); }
    else if (lod!==undefined) { fn="textureSampleLevel"; params.push(depth?"i32("+lod+")":lod); }
    else if (bias!==undefined) { fn="textureSampleBias"; params.push(bias); }
    else fn="textureSample";
    if (offset) params.push(offset);
  }
  let expr=fn+"("+params.join(", ")+")";
  if (!compare && depth && !gather && type && s.type(type).kind==="vector")
    expr=s.name(type)+"("+expr+", 0.0, 0.0, 1.0)";
  return expr;
}
