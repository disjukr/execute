// SPDX-License-Identifier: MIT
import {checkTranslation,layoutFor,signatureKey} from './stage-contract.js';

export function createShaderService(device,url) {
  let worker,abort,emptyLayout;
  let tail=Promise.resolve(),generation=0;
  const stages=new Map(),pipelines=new Map();
  function dispose() {
    generation++;
    abort?.();
    worker?.terminate();
    worker=undefined;
    stages.clear();
    pipelines.clear();
  }
  // Translation uses a single worker and one response handler. Share jobs
  // for identical stages and serialize distinct requests to that worker.
  function cached(cache,key,build) {
    if (cache.has(key)) return cache.get(key);
    const result=build();
    if (cache.size>=64) cache.delete(cache.keys().next().value);
    cache.set(key,result);
    result.catch(()=>{ if (cache.get(key)===result) cache.delete(key); });
    return result;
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
      const epoch=generation;
      const stage=kind==='layout'?'vertex':kind;
      const key=stage+Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256',bytes))).join('.');
      if (epoch!==generation) throw Error("Shader service reset");
      const record=await cached(stages,key,async()=>{
        const translation=tail.then(()=>{
          if (epoch!==generation) throw Error("Shader service reset");
          return compile(stage,bytes);
        });
        tail=translation.catch(()=>{});
        const value=await translation;
        checkTranslation(stage,value);
        const module=device.createShaderModule({code:value.wgsl});
        const info=await module.getCompilationInfo();
        if (info.messages.some(m=>m.type==='error')) throw Error('WGSL validation failed');
        return {key,kind:stage,module,input:value.input};
      });
      if (epoch!==generation) throw Error("Shader service reset");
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
    return cached(pipelines,key,()=>device.createRenderPipelineAsync({
        layout:emptyLayout??=device.createPipelineLayout({bindGroupLayouts:[]}),
        vertex:{module:vs.module,entryPoint:'main',buffers:[layout.buffer]},
        fragment:{module:ps.module,entryPoint:'main',targets:[{format:'bgra8unorm'}]},
        primitive:{topology:'triangle-list'},
      }));
  }
  return {create,pipeline,async validateBound(...args){return !!await pipeline(...args);},
    release(){ /* immutable modules are retained by the bounded device cache */ },dispose};
}
