// SPDX-License-Identifier: MIT
import {checkTranslation,layoutFor,signatureKey} from './stage-contract.js';

export function createShaderService(device,url) {
  let worker,abort;
  const stages=new Map(),pipelines=new Map();
  function dispose() {
    abort?.();
    worker?.terminate();
    worker=undefined;
    stages.clear();
    pipelines.clear();
  }
  function compile(stage,bytes) {
    worker??=new Worker(url);
    return new Promise((resolve,reject)=>{
      const timer=setTimeout(()=>dispose(),15000);
      const done=()=>{clearTimeout(timer);abort=undefined;};
      abort=()=>{done();reject(Error('DXBC worker stopped'));};
      worker.onerror=()=>dispose();
      worker.onmessage=({data})=>{
        done();
        if (data.error) reject(Error(data.error));
        else resolve(data.value);
      };
      worker.postMessage({stage,bytes});
    });
  }
  async function create({kind,layout,bytes,persistent}) {
    try {
      const stage=kind==='layout'?'vertex':kind;
      const key=stage+Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256',bytes))).join('.');
      let record=stages.get(key);
      if (!record) {
        const value=await compile(stage,bytes);
        checkTranslation(stage,value);
        const module=device.createShaderModule({code:value.wgsl});
        const info=await module.getCompilationInfo();
        if (info.messages.some(m=>m.type==='error')) throw Error('WGSL validation failed');
        record={key,kind:stage,module,input:value.input};
        if (stages.size>=64) stages.delete(stages.keys().next().value);
        stages.set(key,record);
      }
      if (kind==='layout') {
        const buffer=layoutFor(layout,record.input);
        return persistent ? {kind,buffer,signature:signatureKey(record.input)} : null;
      }
      return persistent ? record : null;
    } catch (error) {
      throw Object.assign(error,{code:'invalid-input'});
    }
  }
  async function pipeline(vs,ps,layout) {
    if (signatureKey(vs.input)!==layout.signature) throw Object.assign(Error('Signature mismatch'),{code:'invalid-input'});
    const key=vs.key+ps.key;
    if (!pipelines.has(key)) {
      const result=await device.createRenderPipelineAsync({
        layout:device.createPipelineLayout({bindGroupLayouts:[]}),
        vertex:{module:vs.module,entryPoint:'main',buffers:[layout.buffer]},
        fragment:{module:ps.module,entryPoint:'main',targets:[{format:'bgra8unorm'}]},
        primitive:{topology:'triangle-list'},
      });
      if (pipelines.size>=64) pipelines.delete(pipelines.keys().next().value);
      pipelines.set(key,result);
    }
    return pipelines.get(key);
  }
  return {create,pipeline,async validateBound(...args){return !!await pipeline(...args);},
    release(){ /* immutable modules are retained by the bounded device cache */ },dispose};
}
