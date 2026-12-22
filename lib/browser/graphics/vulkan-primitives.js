// SPDX-License-Identifier: MIT
import {primitiveLayout} from "./spirv/primitives.js";

// Stage order in the Vulkan creation array is arbitrary. Translation of
// a geometry shader needs the preceding stage's output record layout.
export function orderedStages(msg) {
  const stages=msg.stages??[];
  return stages.length>1?[...stages].sort((a,b)=>a.stage-b.stage):stages;
}

export function primitiveOptions(msg,opts,stages,vkFormat,device) {
  const previous=stages.at(-1)?.res.expansion;
  if (opts.stage==="fragment") {
    if (previous) opts.pointLocation=primitiveLayout(previous).pointLocation;
  } else if (opts.stage==="geometry") {
    opts.preRaster={source:previous};
  } else if (opts.stage==="vertex") {
    const vi=msg.vertexInputState??{};
    const descriptors=vi.vertexBindingDescriptions??[];
    const topology=msg.inputAssemblyState?.topology??3;
    const last=!!msg.rasterizationState?.provokingVertexLast;
    if ((topology===1 || topology===2) && !msg.dynamicState?.dynamicStates?.includes(1000267002) &&
        device?.features.has("clip-distances")) {
      opts.lineClipLimit=device.limits.maxInterStageShaderVariables;
    }
    opts.preRaster={
      attributes:(vi.vertexAttributeDescriptions??[]).map(a=>({...a,vtx:vkFormat(a.format)?.vtx,
        instance:descriptors.find(b=>b.binding===a.binding)?.inputRate===1})),
      topology,last,
      force:topology===5 || msg.stages.some(st=>st.stage===8) ||
        (last && Object.values(opts.relink??{}).includes("flat")),
    };
  }
}

export function graphicsStages(conn,msg,translated) {
  const pre=translated.filter(s=>s.res.expansion);
  if (!pre.length) return {stages:translated};
  const pipelines=pre.map(st=>{
    // The computation uses exactly the application's Vulkan resources and
    // push ranges for this stage, with a WebGPU compute visibility mask.
    const stage={...st,stage:GPUShaderStage.COMPUTE};
    const layout=conn.pipelineLayout(msg.layout,[stage]);
    const gpu=conn.dev.createComputePipeline({layout:layout.layout,
      compute:{module:stage.module,entryPoint:stage.res.entryPoint},label:"Vulkan "+st.kind+" stage"});
    return {kind:"compute",layout,gpu,stage,stages:[stage],layoutId:msg.layout,variants:new Map()};
  });
  const vs=pre[0],last=pre.at(-1);
  const raster={...last.res.expansion,last:!!msg.rasterizationState?.provokingVertexLast};
  const opts={stage:"vertex",raster,flipY:vs.opts.flipY,relink:vs.opts.relink,internalSlot:vs.opts.internalSlot};
  // Generated line lists use their own vertex shader, including lines
  // from geometry shaders and last-provoking-vertex conversion.
  if (primitiveLayout(raster).arity===2 && conn.dev.features.has("clip-distances"))
    opts.lineClipLimit=conn.dev.limits.maxInterStageShaderVariables;
  const converted=conn.translate(last.mod,opts);
  const checks=[converted.check,...pre.map(st=>st.check)];
  const vertex={...vs,...converted,opts,mod:last.mod,check:Promise.all(checks).then(errors=>errors.find(Boolean))};
  const preRaster={pipelines,raster,...primitiveLayout(raster)};
  return {preRaster,stages:[vertex,...translated.filter(st=>st.kind==="fragment")]};
}

// Number of complete primitives (not vertices) in one instance.
export function primitiveCount(topology,n) {
  switch (topology) {
    case 0: return n;
    case 1: return Math.floor(n/2);
    case 2: return Math.max(0,n-1);
    case 3: return Math.floor(n/3);
    case 4: case 5: return Math.max(0,n-2);
    case 6: return Math.floor(n/4);
    case 7: return Math.max(0,n-3);
    case 8: return Math.floor(n/6);
    case 9: return Math.max(0,Math.floor(n/2)-2);
    default: throw Error("Unsupported primitive topology "+topology);
  }
}

export function updateViewports(ex,k) {
  const views=k.viewports??k.scissors;
  const key=k.viewports?"viewports":"scissors";
  const first=k.firstViewport??k.firstScissor??0;
  const slots=ex[key]??=[];
  if (k.c.endsWith("WithCount")) slots.length=0;
  views.forEach((v,i)=>slots[first+i]=v);
}

function parameters(ex,values,streams=[],viewport) {
  const data=new Uint32Array(16+4*streams.length);
  data.set(values);
  if (viewport) new Float32Array(data.buffer).set([viewport.width,Math.abs(viewport.height)],12);
  streams.forEach(([offset,stride],i)=>data.set([offset,stride],16+4*i));
  const buffer=ex.dev.createBuffer({size:data.byteLength,
    usage:GPUBufferUsage.UNIFORM|GPUBufferUsage.COPY_DST,label:"Vulkan primitive parameters"});
  ex.dev.queue.writeBuffer(buffer,0,data);
  ex.scratch.push(buffer);
  return {buffer};
}

function outputs(ex,count,stride) {
  const size=count*stride;
  if (!Number.isSafeInteger(size) || size>ex.dev.limits.maxStorageBufferBindingSize)
    throw Error("Vulkan vertex output exceeds the WebGPU storage binding size");
  const buffer=ex.dev.createBuffer({size,usage:GPUBufferUsage.STORAGE,label:"Vulkan generated vertices"});
  ex.scratch.push(buffer);
  return {buffer};
}

function dispatch(ex,pipeline,n) {
  // Reuse descriptor specialization, alignment fixes and push data from
  // ordinary compute dispatches. The Vulkan compute state is independent.
  const saved=ex.comp;
  ex.comp={...ex.gfx,pipeline};
  try {
    const groups=Math.ceil(n/64);
    const width=Math.min(groups,ex.dev.limits.maxComputeWorkgroupsPerDimension);
    ex.flushDispatch().dispatchWorkgroups(width,Math.ceil(groups/width));
    ex.copyBack();
    ex.endPass();
  } finally {
    ex.comp=saved;
  }
}

function prepareVertices(ex,k,p) {
  const indexed=k.c==="vkCmdDrawIndexed";
  if (!indexed && k.c!=="vkCmdDraw") throw Error("Expected a direct Vulkan draw");
  const {pipelines}=p.preRaster;
  const instances=k.instanceCount??1, n=indexed?k.indexCount:k.vertexCount;
  const topology=p.dynamic.has(1000267002)?ex.ext.topology:p.msg.inputAssemblyState?.topology??3;
  const prims=primitiveCount(topology,n);
  if (!n || !instances) return;
  const ib=indexed?ex.ib:undefined;
  if (indexed && !ib) throw Error("Missing Vulkan index buffer");
  const first=indexed?k.firstIndex:k.firstVertex;
  const base=indexed?k.vertexOffset:k.firstVertex;
  const indexSize=ib?(ib.format==="uint32"?4:2):0;
  const descriptors=p.msg.vertexInputState?.vertexBindingDescriptions??[];
  const dynamic=p.dynamic.has(1000267005);
  const resources=ex.internal;
  let records,perInstance=n,streams=instances;
  for (const pipeline of pipelines) {
    const {geometry,invocations,maxVertices,stride,bindings}=pipeline.stage.res.expansion;
    const total=geometry?prims*instances*invocations:n*instances;
    if (!total) return;
    const source=bindings.map(binding=>{
      const vb=ex.vbs.get(binding);
      if (!vb) throw Error("Missing Vulkan vertex buffer "+binding);
      resources["vertices"+binding]={buffer:vb.buf};
      const stride=dynamic?ex.ext.strides?.[binding]:descriptors.find(b=>b.binding===binding)?.stride;
      return [vb.offset,stride];
    });
    if (geometry) {
      resources.previousStage=records;
      streams=total;
      perInstance=maxVertices;
    } else resources.indices=ib?{buffer:ib.buf}:dummyIndices(ex);
    resources.params=parameters(ex,[n,instances,prims,total,first,k.firstInstance,base,k.drawIndex,
      indexSize,ib?.offset,topology,0],source);
    records=resources.stageResult=outputs(ex,total*maxVertices,stride);
    dispatch(ex,pipeline,total);
  }
  const output=p.preRaster.raster.geometry?p.preRaster.raster.topology:topology;
  return {records,streams,perInstance,output};
}

// A fixed binding layout serves indexed and non-indexed commands.
function dummyIndices(ex) {
  if (!ex.emptyIndex) {
    const buffer=ex.dev.createBuffer({size:4,usage:GPUBufferUsage.STORAGE});
    ex.scratch.push(buffer);
    ex.emptyIndex={buffer};
  }
  return ex.emptyIndex;
}

export function drawPrimitives(ex,k,p) {
  const prepared=prepareVertices(ex,k,p);
  ex.beginSubpass(true);
  if (!prepared || p.msg.rasterizationState?.rasterizerDiscardEnable) return;
  const {records,streams,perInstance,output}=prepared;
  const {raster,vertices}=p.preRaster;
  const prims=primitiveCount(output,perInstance);
  if (!prims) return;
  ex.internal.rasterInput=records;
  const state=p.msg.viewportState;
  const views=p.dynamic.has(0) || p.dynamic.has(1000267003)?ex.viewports:state?.viewports;
  const rects=p.dynamic.has(1) || p.dynamic.has(1000267004)?ex.scissors:state?.scissors;
  const count=raster.fields.some(f=>f.bi===10)?state?.viewportCount||views?.length||1:1;
  const viewport=ex.viewport,scissor=ex.scissor;
  for (let i=0;i<count;i++) {
    ex.viewport=views?.[i]??viewport;
    ex.scissor=rects?.[i]??scissor;
    ex.internal.params=parameters(ex,[perInstance,streams,prims,0,0,0,0,0,output,0,output,i],[],
      ex.viewport??ex.rp);
    ex.applyDynamic();
    ex.stateVer++;
    if (ex.flushDraw(false)) ex.pass.draw(prims*streams*vertices);
  }
  ex.viewport=viewport;
  ex.scissor=scissor;
  ex.stateVer++;
  ex.applyDynamic();
}
