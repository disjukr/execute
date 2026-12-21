// SPDX-License-Identifier: MIT
import {checkTranslation,layoutFor,signatureKey,sm4Layout} from './stage-contract.js';
import {inputSignatureBlob,linkVertexOutputs} from './sm4.js';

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
      if (kind==='layout') {
        const inputs=inputSignatureBlob(bytes);
        if (inputs) {
          const buffer=sm4Layout(layout,inputs);
          return persistent ? {kind,buffer,signature:JSON.stringify(inputs)} : null;
        }
      }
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
        if (value.profile==='sm4') {
          const {inputs,outputs,uniformBytes,samplesTexture,queriesTexture,textureSlots,samplerSlots,textureDimensions}=value;
          return {key,kind:stage,module,inputs,outputs,uniformBytes,samplesTexture,queriesTexture,textureSlots,samplerSlots,textureDimensions,
            ...(stage==='vertex' ? {wgsl:value.wgsl} : {interpolation:value.interpolation})};
        }
        return {key,kind:stage,module,input:value.input};
      });
      if (epoch!==generation) throw Error("Shader service reset");
      if (kind==='layout') {
        if (record.inputs) {
          const buffer=sm4Layout(layout,record.inputs);
          return persistent ? {kind,buffer,signature:JSON.stringify(record.inputs)} : null;
        }
        const buffer=layoutFor(layout,record.input);
        return persistent ? {kind,buffer,signature:signatureKey(record.input)} : null;
      }
      return persistent ? record : null;
    } catch (error) {
      throw Object.assign(error,{code:'invalid-input'});
    }
  }
  async function pipeline(vs,ps,layout,{format='bgra8unorm',stride=layout.buffer?.arrayStride,
      topology='triangle-list',indexed,cullMode='none',frontFace='cw',depthStencil,blend,writeMask=15,streams=[],images,multisample}={}) {
    const {additional=[],...first}=layout.buffer ?? {};
    const buffers=layout.generated ? [] : [first,...additional];
    const strides=layout.generated ? [] : [stride,...streams.map(s=>s.stride)];
    const signature=vs.inputs ? JSON.stringify(vs.inputs) : signatureKey(vs.input);
    if (signature!==layout.signature || !!vs.inputs!==!!ps.inputs ||
        ps.inputs?.some(r=>!vs.outputs.some(o=>r.reg===o.reg && r.system===o.system && r.width===o.width)) ||
        buffers.length!==strides.length || buffers.length>(device.limits?.maxVertexBuffers ?? 8) ||
        (layout.buffer && strides.some((n,i)=>!Number.isInteger(n) || n%4 || (n && n<buffers[i].arrayStride) || n>2048)))
      throw Object.assign(Error('Signature or stride mismatch'),{code:'invalid-input'});
    // WebGPU fixes the restart index in the strip pipeline. A list or a
    // non-indexed strip has no index format dependency.
    const stripIndexFormat=indexed && (topology==='line-strip' || topology==='triangle-strip')
      ? indexed.index.width===2 ? 'uint16' : 'uint32' : undefined;
    // Only shaders querying dimensions need to distinguish null SRVs from
    // zero-filled textures. Specialize by slot presence, never by image ID.
    const boundViews=ps.queriesTexture && images ?
      images.reduce((mask,image,i)=>image ? mask|(1<<i) : mask,0) : undefined;
    const key=JSON.stringify([vs.key,ps.key,layout.buffer,strides,format,topology,stripIndexFormat,
      cullMode,frontFace,depthStencil,blend,writeMask,boundViews,multisample]);
    return cached(pipelines,key,()=>{
      const entries=[];
      for (const [binding,stage] of [vs,ps].entries()) {
        if (stage.uniformBytes) entries.push({binding,visibility:binding ? 2 : 1,
          buffer:{type:'uniform',minBindingSize:stage.uniformBytes}});
      }
      if (ps.samplesTexture) {
        (ps.textureSlots ?? [0]).forEach((_,i)=>entries.push({binding:2+i*2,visibility:2,
          texture:{sampleType:"float",...(ps.textureDimensions?.[i]==="3d" ? {viewDimension:"3d"} : {})}}));
        (ps.samplerSlots ?? [0]).forEach((_,i)=>entries.push({binding:3+i*2,visibility:2,sampler:{type:"filtering"}}));
      }
      const pipelineLayout=entries.length
        ? device.createPipelineLayout({bindGroupLayouts:[device.createBindGroupLayout({entries})]})
        : emptyLayout??=device.createPipelineLayout({bindGroupLayouts:[]});
      const linked=linkVertexOutputs(vs,ps);
      return device.createRenderPipelineAsync({
        layout:pipelineLayout,
        vertex:{module:linked ? device.createShaderModule({code:linked}) : vs.module,
          entryPoint:'main',buffers:buffers.map((b,i)=>({...b,arrayStride:strides[i]}))},
        fragment:{module:ps.module,entryPoint:'main',targets:[{format,blend,writeMask}],
          ...(boundViews!==undefined ? {constants:{boundViews}} : {})},
        primitive:{topology,stripIndexFormat,cullMode,frontFace},
        ...(multisample ? {multisample} : {}),
        depthStencil,
      });
    });
  }
  return {create,pipeline,async validateBound(...args){return !!await pipeline(...args);},
    release(){ /* immutable modules are retained by the bounded device cache */ },dispose};
}
