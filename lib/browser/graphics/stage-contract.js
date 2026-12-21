// SPDX-License-Identifier: MIT
const exact=(value,keys)=>value!==null && typeof value==="object" &&
  Object.keys(value).length===keys.length && keys.every(key=>Object.hasOwn(value,key));
export const validStage=value=>value==="vertex" || value==="pixel";
function sm4Signature(registers) {
  return Array.isArray(registers) && registers.length<=16 &&
    new Set(registers.map(r=>r?.reg)).size===registers.length && registers.every(r=>
      exact(r,["semantic","index","reg","system","width",...(r?.type!==undefined ? ["type"] : [])]) &&
      (r.type===undefined || (r.system===0 && (r.type==="u32" || r.type==="i32"))) &&
      typeof r.semantic==="string" && /^[A-Z_][A-Z0-9_]{0,31}$/.test(r.semantic) &&
      Number.isInteger(r.index) && r.index>=0 && r.index<32 &&
      Number.isInteger(r.reg) && r.reg>=0 && r.reg<16 &&
      (r.system===0 || r.system===1 || (r.index===0 && r.width===1 &&
        ((r.system===6 && r.semantic==="SV_VERTEXID") || (r.system===8 && r.semantic==="SV_INSTANCEID")))) &&
      [1,2,3,4].includes(r.width));
}

// The shader sees four float components for R8G8B8A8_UNORM, but the
// input assembler advances just four bytes, including for APPEND_ALIGNED.
const vertexFormats=new Map([
  [2, [4,16,"float32x4"]], [6, [3,12,"float32x3"]], [16, [2,8,"float32x2"]],
  [28, [4,4,"unorm8x4"]], [41, [1,4,"float32"]],
]);

export function sm4Layout(description, inputs) {
  const elements=Array.isArray(description) ? description : [description];
  if (!sm4Signature(inputs) || !inputs.length || elements.length<inputs.length || elements.length>16)
    throw Error("Vertex element count does not match the input signature");
  const slots=new Map(), names=new Set();
  let matched=0;
  for (const element of elements) {
    const {semantic,index,format,offset,slot,classification,stepRate}=element;
    const name=semantic.toUpperCase(), key=name+":"+index;
    const r=inputs.find(r=>r.semantic===name && r.index===index);
    const [,bytes,gpuFormat]=vertexFormats.get(format)??[];
    const stepMode=classification===1 ? "instance" : "vertex";
    const stream=slots.get(slot) ?? {end:0,arrayStride:0,stepMode,attributes:[]};
    const start=offset===0xffffffff ? stream.end : offset;
    if (!bytes || r?.system || !Number.isInteger(slot) || slot<0 || slot>=32 ||
        (classification!==0 && classification!==1) || stepRate!==classification || stepMode!==stream.stepMode ||
        !Number.isInteger(start) || start<0 || start%4 || start+bytes>2048 ||
        !Number.isInteger(index) || index<0 || names.has(key))
      throw Error("Unsupported input slot, element or format");
    names.add(key);
    // Unused elements still advance APPEND_ALIGNED_ELEMENT. WebGPU performs
    // the same truncation and (0,0,0,1) fill for float inputs as the D3D IA.
    stream.end=start+bytes;
    slots.set(slot,stream);
    if (!r) continue;
    stream.arrayStride=Math.max(stream.arrayStride,stream.end);
    stream.attributes.push({shaderLocation:r.reg,offset:start,format:gpuFormat});
    matched++;
  }
  if (matched!==inputs.length) throw Error("Missing vertex shader input");
  // Match the guest's compact stream order, even for sparse IA slots.
  const [first,...additional]=Array.from(slots.keys()).sort((a,b)=>a-b).map(slot=>{
    const {arrayStride,attributes,stepMode}=slots.get(slot);
    return {arrayStride,attributes,stepMode};
  });
  return additional.length ? {...first,additional} : first;
}

function slots(value, limit) {
  return Array.isArray(value) && value.length<=16 &&
    new Set(value).size===value.length &&
    value.every(slot=>Number.isInteger(slot) && slot>=0 && slot<limit);
}

export function checkTranslation(stage, value) {
  if (value?.profile!=="sm4" || !validStage(stage) || value.stage!==stage || !sm4Signature(value.inputs) || !sm4Signature(value.outputs) ||
      typeof value.wgsl!=="string" || !value.wgsl.length ||
      !Number.isInteger(value.uniformBytes) || value.uniformBytes<0 || value.uniformBytes>65536 ||
      (value.interpolation!==undefined && (stage!=="pixel" || !Array.isArray(value.interpolation) ||
        value.interpolation.length>16 || !value.interpolation.every((mode,reg)=>
          Number.isInteger(mode) && mode>0 && mode<=7 && value.inputs.some(r=>r.reg===reg && !r.system)))) ||
      (value.samplesTexture!==undefined && (typeof value.samplesTexture!=="boolean" ||
        (value.samplesTexture && stage!=="pixel"))) ||
      ((value.textureSlots!==undefined || value.samplerSlots!==undefined) &&
        (!slots(value.textureSlots,128) || !slots(value.samplerSlots,16) ||
          !!value.textureSlots.length!==!!value.samplesTexture ||
          (!value.samplesTexture && value.samplerSlots.length))) ||
      (value.queriesTexture!==undefined && (typeof value.queriesTexture!=="boolean" ||
        (value.queriesTexture && !value.textureSlots?.length))) ||
      (value.textureDimensions!==undefined && (!Array.isArray(value.textureDimensions) ||
        value.textureDimensions.length!==value.textureSlots?.length ||
        !value.textureDimensions.every(dim=>dim==="2d" || dim==="3d"))) ||
      value.uniformBytes%16 || !value.outputs.length)
    throw Error("Invalid SM4 reflection");
}
