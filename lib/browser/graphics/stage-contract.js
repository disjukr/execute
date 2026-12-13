// SPDX-License-Identifier: MIT
const exact=(value,keys)=>value!==null && typeof value==="object" &&
  Object.keys(value).length===keys.length && keys.every(key=>Object.hasOwn(value,key));
export const maxStageBytes=65536;
export const maxStageOutput=131072;
export const stageDigest="76fd5151bb407c71e3f9b503e049c4110641f90b39b655c9d31bff9112f6e1f9";
export const stageCompilerBytes=1054861;
export const validStage=value=>value==="vertex" || value==="pixel";
export const ownerToken=value=>typeof value==="string" && value.length>0 && value.length<=128;

function original(varying, semantic, system) {
  return exact(varying,["semantic","index","system","type","width","register","mask","readWriteMask"]) &&
    typeof varying.semantic==="string" && /^[A-Za-z0-9_]{1,32}$/.test(varying.semantic) &&
    varying.semantic.toUpperCase()===semantic && varying.index===0 && varying.system===system &&
    varying.type==="float32" && varying.width===4 && varying.register===0 && varying.mask===15 &&
    Number.isInteger(varying.readWriteMask) && varying.readWriteMask>=0 && varying.readWriteMask<=15;
}

export function checkTranslation(stage, value) {
  if (!validStage(stage) || !exact(value,["stage","input","output","wgsl"]) || value.stage!==stage ||
      typeof value.wgsl!=="string" || !value.wgsl.length || value.wgsl.length>maxStageOutput ||
      (stage==="vertex" ? !original(value.input,"POSITION","none") ||
        !original(value.output,"SV_POSITION","position") :
        value.input!==null || !original(value.output,"SV_TARGET","target0")))
    throw Error("Shader reflection outside the fixture profile");
}

export function layoutFor(desc, input) {
  if (!original(input,"POSITION","none") ||
      !exact(desc,["semantic","index","format","slot","offset","classification","stepRate"]) ||
      typeof desc.semantic!=="string" || !/^[A-Za-z0-9_]{1,32}$/.test(desc.semantic) ||
      desc.semantic.toUpperCase()!==input.semantic.toUpperCase() || desc.index!==input.index ||
      desc.format!==2 || desc.slot!==0 || desc.offset!==0 || desc.classification!==0 || desc.stepRate!==0)
    throw Error("Vertex input layout does not match the reflected signature");
  return {arrayStride:16,stepMode:"vertex",attributes:[{
    shaderLocation:input.register,offset:desc.offset,format:"float32x4",
  }]};
}

export const signatureKey=input=>JSON.stringify([
  input.semantic.toUpperCase(),input.index,input.system,input.type,input.width,
  input.register,input.mask,input.readWriteMask,
]);
