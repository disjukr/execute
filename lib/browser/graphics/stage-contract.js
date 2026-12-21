// SPDX-License-Identifier: MIT
import {register} from "./sm4-io.js";

const exact=(value,keys)=>value!==null && typeof value==="object" &&
  Object.keys(value).length===keys.length && keys.every(key=>Object.hasOwn(value,key));
export const validStage=value=>value==="vertex" || value==="pixel";
function sm4Signature(registers) {
  return Array.isArray(registers) && registers.length<=32 &&
    new Set(registers.map(r=>r && register(r))).size===registers.length && registers.every(r=>
      exact(r,["semantic","index","reg","system","width",...(r?.type!==undefined ? ["type"] : [])]) &&
      (r.type===undefined || r.type==="u32" || r.type==="i32") &&
      typeof r.semantic==="string" && /^[A-Z_][A-Z0-9_]{0,31}$/.test(r.semantic) &&
      Number.isInteger(r.index) && r.index>=0 && r.index<=0xffffffff &&
      Number.isInteger(r.reg) && r.reg>=0 && (r.reg<32 || (r.reg===0xffffffff && r.width===1 &&
        ["SV_DEPTH","SV_DEPTHLESSEQUAL","SV_DEPTHGREATEREQUAL","SV_COVERAGE"].includes(r.semantic))) &&
      (r.system===0 || (r.system===1 && r.semantic==="SV_POSITION" && r.width===4) ||
        (r.system===2 && r.semantic==="SV_CLIPDISTANCE") ||
        (r.system===3 && r.semantic==="SV_CULLDISTANCE") ||
        (r.index===0 && r.width===1 && r.system>=4 &&
          r.semantic===["SV_RENDERTARGETARRAYINDEX","SV_VIEWPORTARRAYINDEX","SV_VERTEXID",
            "SV_PRIMITIVEID","SV_INSTANCEID","SV_ISFRONTFACE","SV_SAMPLEINDEX"][r.system-4])) &&
      [1,2,3,4].includes(r.width));
}

// DXGI_FORMAT -> byte width and GPUVertexFormat. APPEND_ALIGNED_ELEMENT
// uses the storage width even when the IA expands each lane to 32 bits.
const vertexFormats=new Map([
  [2,[16,"float32x4"]], [3,[16,"uint32x4"]], [4,[16,"sint32x4"]],
  [6,[12,"float32x3"]], [7,[12,"uint32x3"]], [8,[12,"sint32x3"]],
  [10,[8,"float16x4"]], [11,[8,"unorm16x4"]], [12,[8,"uint16x4"]], [13,[8,"snorm16x4"]], [14,[8,"sint16x4"]],
  [16,[8,"float32x2"]], [17,[8,"uint32x2"]], [18,[8,"sint32x2"]],
  [24,[4,"unorm10-10-10-2"]], [28,[4,"unorm8x4"]], [30,[4,"uint8x4"]], [31,[4,"snorm8x4"]], [32,[4,"sint8x4"]],
  [34,[4,"float16x2"]], [35,[4,"unorm16x2"]], [36,[4,"uint16x2"]], [37,[4,"snorm16x2"]], [38,[4,"sint16x2"]],
  [41,[4,"float32"]], [42,[4,"uint32"]], [43,[4,"sint32"]],
  [49,[2,"unorm8x2"]], [50,[2,"uint8x2"]], [51,[2,"snorm8x2"]], [52,[2,"sint8x2"]],
  [54,[2,"float16"]], [56,[2,"unorm16"]], [57,[2,"uint16"]], [58,[2,"snorm16"]], [59,[2,"sint16"]],
  [61,[1,"unorm8"]], [62,[1,"uint8"]], [63,[1,"snorm8"]], [64,[1,"sint8"]], [87,[4,"unorm8x4-bgra"]],
]);

export function sm4Layout(description, inputs) {
  const elements=Array.isArray(description) ? description : [description];
  if (!sm4Signature(inputs) || !inputs.length || elements.length>32)
    throw Error("Vertex element count does not match the input signature");
  const attributes=inputs.filter(r=>r.system!==6 && r.system!==8);
  const slots=new Map(), names=new Set();
  let matched=0;
  for (const element of elements) {
    const {semantic,index,format,offset,slot,classification,stepRate}=element;
    const name=semantic.toUpperCase(), key=name+":"+index;
    const r=attributes.find(r=>r.semantic===name && r.index===index);
    const [bytes,gpuFormat]=vertexFormats.get(format)??[];
    const type=gpuFormat?.startsWith("uint") ? "u32" : gpuFormat?.startsWith("sint") ? "i32" : undefined;
    const stepMode=classification===1 ? "instance" : "vertex";
    const stream=slots.get(slot) ?? {end:0,arrayStride:0,stepMode,attributes:[]};
    const alignment=Math.min(bytes,4);
    const start=offset===0xffffffff ? Math.ceil(stream.end/alignment)*alignment : offset;
    if (!bytes || r?.system || (r && r.type!==type) || !Number.isInteger(slot) || slot<0 || slot>=32 ||
        (classification!==0 && classification!==1) || stepRate!==classification || stepMode!==stream.stepMode ||
        !Number.isInteger(start) || start<0 || start%alignment || start+bytes>2048 ||
        !Number.isInteger(index) || index<0 || names.has(key))
      throw Error("Unsupported input slot, element or format");
    names.add(key);
    // Unused elements still advance APPEND_ALIGNED_ELEMENT. WebGPU performs
    // the same truncation and (0,0,0,1) fill for float inputs as the D3D IA.
    stream.end=start+bytes;
    slots.set(slot,stream);
    if (!r) continue;
    stream.arrayStride=Math.max(stream.arrayStride,(stream.end+3)&~3);
    stream.attributes.push({shaderLocation:r.reg,offset:start,format:gpuFormat});
    matched++;
  }
  if (matched!==attributes.length) throw Error("Missing vertex shader input");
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
        value.interpolation.length>32 || !value.interpolation.every((mode,reg)=>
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
