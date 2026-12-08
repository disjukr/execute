import {exact, reject, validBytes, validId} from "./worker-contract.js";
import {checkTranslation, maxStageBytes, maxStageOutput, ownerToken, stageCompilerBytes, stageDigest, validStage}
  from "./stage-contract.js";

let wasm, renderer, pending, busy=false, lastId=0;
async function hash(bytes) {
  return [...new Uint8Array(await crypto.subtle.digest("SHA-256",bytes))]
    .map(byte=>byte.toString(16).padStart(2,"0")).join("");
}

async function initialize(bytes,port) {
  if (wasm || !validBytes(bytes,stageCompilerBytes) || bytes.byteLength!==stageCompilerBytes ||
      !(port instanceof MessagePort)) throw Error("Invalid stage compiler initialization");
  if (await hash(bytes)!==stageDigest) throw Error("Stage compiler SHA-256 mismatch");
  const module=await WebAssembly.compile(bytes);
  if (WebAssembly.Module.imports(module).length) throw Error("Unexpected compiler imports");
  wasm=(await WebAssembly.instantiate(module)).exports;
  renderer=port;
  renderer.onmessage=({data})=>{
    if (!pending || pending.id!==data?.id) return;
    const {resolve,fail}=pending;
    pending=null;
    if (exact(data,["id","handle"])) resolve({handle:data.handle});
    else if (exact(data,["id","validated"]) && data.validated===true) resolve({validated:true});
    else if (exact(data,["id","error","code"]) && typeof data.error==="string")
      fail(Object.assign(Error(data.error),{code:data.code}));
    else fail(Error("Invalid owning renderer response"));
  };
}

async function stage({id,stage,owner,bytes}, sdk) {
  if (!wasm || !ownerToken(owner) || !validStage(stage) || !validBytes(bytes,maxStageBytes))
    throw Error("Invalid standalone shader request");
  const index=stage==="vertex" ? 0 : 1;
  const digest=await hash(bytes);
  const at=wasm.reserve(index,bytes.byteLength);
  if (!at) throw Error("Compiler staging allocation failed");
  new Uint8Array(wasm.memory.buffer,at,bytes.byteLength).set(new Uint8Array(bytes));
  const status=wasm.compile_stage(index), length=wasm.output_len();
  if (!length || length>maxStageOutput) throw Error("Compiler result exceeds fixture bounds");
  const result=JSON.parse(new TextDecoder().decode(
    new Uint8Array(wasm.memory.buffer,wasm.output_ptr(),length)));
  if (status) throw Error(result.error || "Shader not supported");
  checkTranslation(stage,result);
  return new Promise((resolve,fail)=>{
    pending={id,resolve,fail};
    try { renderer.postMessage({id,owner,digest,compiler:stageDigest,stage,result,...(sdk ? {sdk} : {})}); }
    catch (error) { pending=null; fail(error); }
  });
}

self.onmessage=async ({data})=>{
  const id=data?.id;
  if (!validId(id) || id<=lastId) return reject(self,id,"Invalid compiler request ID");
  lastId=id;
  if (busy) return reject(self,id,"Stage compiler queue is full");
  busy=true;
  try {
    if (data.op==="initialize" && exact(data,["id","op","wasm","port"])) {
      await initialize(data.wasm,data.port);
      self.postMessage({id,ok:true});
    } else if (data.op==="stage" && exact(data,["id","op","stage","owner","bytes"])) {
      self.postMessage({id,...await stage(data)});
    } else if (data.op==="sdk" && exact(data,["id","op","kind","owner","bytes","persistent","desc"])) {
      const {kind,persistent,desc}=data;
      if ((!validStage(kind) && kind!=="layout") || typeof persistent!=="boolean" ||
          (kind!=="layout" && desc!==null)) throw Error("Invalid SDK shader request");
      self.postMessage({id,...await stage({...data,stage:kind==="layout" ? "vertex" : kind},
        {kind,persistent,desc})});
    } else throw Error("Unsupported stage compiler request");
  } catch (error) {
    if (data?.op==="sdk") self.postMessage({id,error:String(error?.message ?? error).slice(0,512),
      code:["device-lost","busy","unsupported"].includes(error.code) ? error.code : "invalid-input"});
    else reject(self,id,error);
  } finally {
    busy=false;
  }
};
