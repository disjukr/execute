// SPDX-License-Identifier: MIT
import {createPaintRenderer,decodePaint} from './d2d-renderer.js';
import {createShaderService} from './dxbc.js';
import {createGraphicsDevice} from './contract.js';
import {wineDxtDecoder} from './dxt.js';
import {createWebGpuBackend} from './webgpu.js';
import {bindDxgiProcesses} from './dxgi-test-device.js';
import {createDxgiSnapshotRegistry} from './dxgi-snapshot-registry.js';

// ANGLE often binds one input slot per attribute, with the same interleaved
// buffer bound at several offsets. WebGPU needs only one binding for these
// attributes. Keep vertex and instance fetches separate even if they alias.
export function vertexBindings(layout,vertex,offset,options) {
  if (!layout.buffer) return {layout,vertex,offset,options};
  const {additional=[],...primary}=layout.buffer;
  const formats=[primary,...additional];
  const bindings=[{handle:vertex,offset,stride:options.stride},...options.streams??[]];
  if (bindings.length!==formats.length)
    throw Object.assign(Error("Input slot count mismatch"),{code:"invalid-input"});
  const groups=[];
  for (const [i,b] of bindings.entries()) {
    const f=formats[i], instance=f.stepMode==="instance";
    const target=groups.find(g=>g.handle===b.handle && g.stride===b.stride && g.instance===instance &&
      b.offset>=g.offset && b.offset-g.offset+f.arrayStride<=b.stride);
    if (!target) {
      groups.push({...b,instance,format:{...f,attributes:f.attributes.slice()}});
      continue;
    }
    const delta=b.offset-target.offset;
    target.format.arrayStride=Math.max(target.format.arrayStride,delta+f.arrayStride);
    for (const a of f.attributes) target.format.attributes.push({...a,offset:a.offset+delta});
  }
  const [first,...rest]=groups;
  const buffer=rest.length ? {...first.format,additional:rest.map(g=>g.format)} : first.format;
  const streams=rest.length ? rest.map(({format,...b})=>b) : undefined;
  return {layout:{...layout,buffer},vertex:first.handle,offset:first.offset,
    options:{...options,streams,instanceFirst:first.instance}};
}

// Timestamp writes use the same queue as the draws they bracket. No host
// wall clock is substituted for GPU time on adapters without timestamp-query.
async function measureGpu(gpu,kind) {
  if (kind!==2 || !gpu.features.has('timestamp-query')) {
    await gpu.queue.onSubmittedWorkDone();
    if (kind===0) return 1n;
    return kind===3 && gpu.features.has('timestamp-query') ? 1000000000n : 0n;
  }
  const set=gpu.createQuerySet({type:'timestamp',count:1});
  let resolve,read;
  try {
    resolve=gpu.createBuffer({size:8,usage:GPUBufferUsage.QUERY_RESOLVE|GPUBufferUsage.COPY_SRC});
    read=gpu.createBuffer({size:8,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    const encoder=gpu.createCommandEncoder();
    encoder.beginComputePass({timestampWrites:{querySet:set,endOfPassWriteIndex:0}}).end();
    encoder.resolveQuerySet(set,0,1,resolve,0);
    encoder.copyBufferToBuffer(resolve,0,read,0,8);
    gpu.queue.submit([encoder.finish()]);
    await read.mapAsync(GPUMapMode.READ);
    return new DataView(read.getMappedRange()).getBigUint64(0,true);
  } finally {
    read?.destroy();
    resolve?.destroy();
    set.destroy();
  }
}

// Share the WebGPU device across a launch, with a private D3D resource
// table, command stream and device status for each guest process.
export async function createD3D11Runtime(base) {
  let gpu,paint,decoder;
  const backend=await createWebGpuBackend({renderTargetClear:true,fixtureTriangle:true,compressedTextures:true,
    browserDevice:device=>{gpu=device;},
    paint2D(target,bytes,bitmap,source) {
      const packet=decodePaint(bytes,bitmap,source);
      if (!packet) throw Object.assign(Error('Invalid 2D paint'),{code:'invalid-input'});
      paint??=createPaintRenderer(gpu);
      paint(target,packet);
    },
  });
  const shaderService=createShaderService(gpu,new URL('d3d11/dxbc-worker.js',base));
  const graphics=createGraphicsDevice(backend);
  const constantBuffers=[],samplers=new Map();
  const emptyViews=new Map(),sampleViews=new WeakMap();
  const mipViews=new WeakMap();
  function createSampleView(image,dimension,range) {
    const view=dimension==="3d" ? {dimension,...range} : {dimension,arrayLayerCount:1};
    // An A8 volume stored as R8 exposes only the alpha channel to D3D.
    if (image.format==="a8unorm") view.swizzle="000r";
    return image.gpuTexture.createView(view);
  }
  function sampleView(image,dimension="2d",range) {
    if (image) {
      if (range) {
        let views=mipViews.get(image.gpuTexture);
        if (!views) mipViews.set(image.gpuTexture,views=new Map());
        const key=range.baseMipLevel<<8|range.mipLevelCount;
        if (!views.has(key)) views.set(key,createSampleView(image,dimension,range));
        return views.get(key);
      }
      let view=sampleViews.get(image.gpuTexture);
      if (!view) {
        view=createSampleView(image,dimension);
        sampleViews.set(image.gpuTexture,view);
      }
      return view;
    }
    // Reading a null D3D11 SRV returns zero in every channel.
    if (!emptyViews.has(dimension)) emptyViews.set(dimension,
      gpu.createTexture({dimension,size:[1,1,1],format:"rgba8unorm",usage:GPUTextureUsage.TEXTURE_BINDING}).createView());
    return emptyViews.get(dimension);
  }
  function sampler(bits) {
    if (!samplers.has(bits)) {
      const mode=[null,"repeat","mirror-repeat","clamp-to-edge"];
      samplers.set(bits,gpu.createSampler({
        minFilter:bits&16?"linear":"nearest",magFilter:bits&4?"linear":"nearest",
        mipmapFilter:bits&1?"linear":"nearest",maxAnisotropy:1+(bits>>>16&15),
        addressModeU:mode[bits>>>8&15],addressModeV:mode[bits>>>12&15],addressModeW:mode[bits>>>20&3] ?? "clamp-to-edge",
      }));
    }
    return samplers.get(bits);
  }
  const device={
    ...graphics,device:graphics.deviceId,lost:backend.lost,waitForSubmissions:()=>backend.waitForIdle(),
    measureGpu:kind=>measureGpu(gpu,kind),
    textureClears:true,textureSnapshots:true,immutableVertexBuffers:true,
    async drawFixtureTriangles(target,buffer,offset,first,count,vs,ps,layout) {
      const pipeline=await shaderService.pipeline(vs,ps,layout);
      return graphics.drawFixtureTriangles(target,buffer,offset,first,count,pipeline);
    },
    createDepth(width,height,format,sampleCount=1) {
      // WebGPU makes combined 32-bit depth and stencil optional.
      if (format==='depth32float-stencil8' && !gpu.features.has(format)) format='depth24plus-stencil8';
      return gpu.createTexture({size:[width,height],format,sampleCount,usage:GPUTextureUsage.RENDER_ATTACHMENT});
    },
    clearDepth(depth,flags,z,stencil) {
      const encoder=gpu.createCommandEncoder();
      encoder.beginRenderPass({colorAttachments:[],depthStencilAttachment:{
        view:depth.createView(),depthLoadOp:flags&1?'clear':'load',depthClearValue:z,depthStoreOp:'store',
        ...(depth.format==='depth32float' ? {} : {
          stencilLoadOp:flags&2?'clear':'load',stencilClearValue:stencil,stencilStoreOp:'store',
        }),
      }}).end();
      gpu.queue.submit([encoder.finish()]);
    },
    async drawGeometry(target,vertex,offset,first,count,vs,ps,layout,options,depth,constants) {
      ({layout,vertex,offset,options}=vertexBindings(layout,vertex,offset,options));
      const draw=options.indexed ?? {};
      const pipeline=await shaderService.pipeline(vs,ps,layout,options);
      const entries=[];
      for (const [binding,stage] of [vs,ps].entries()) {
        const size=stage.uniformBytes;
        if (!size) continue;
        // Ordered writes and draws share the same queue. Reuse each stage's
        // storage after submit without waiting for a GPU fence per frame.
        const buffer=constantBuffers[binding]??=gpu.createBuffer({
          size:65536,usage:GPUBufferUsage.UNIFORM|GPUBufferUsage.COPY_DST,
        });
        gpu.queue.writeBuffer(buffer,0,constants[binding],0,size);
        entries.push({binding,resource:{buffer,size}});
      }
      const state={volumeTarget:options.volumeTarget,topology:options.topology,stride:options.stride,streams:options.streams,depth,
        generated:layout.generated,inlineVertices:options.inlineVertices,
        instances:options.instances,instanceFirst:options.instanceFirst,
        index:draw.index,scissor:options.scissor,
        stencilReference:options.stencilReference,viewport:options.viewport};
      const bind=entries=>gpu.createBindGroup({layout:pipeline.getBindGroupLayout(0),entries});
      if (ps.samplesTexture) {
        state.images=options.images;
        state.textureBindings=images=>bind([...entries,
          ...images.map((image,i)=>({binding:2+i*2,resource:sampleView(image,ps.textureDimensions?.[i],options.mipRanges?.[i])})),
          ...options.samplers.map((bits,i)=>({binding:3+i*2,resource:sampler(bits)})),
        ]);
      } else if (entries.length) state.bindings=bind(entries);
      return graphics.drawFixtureTriangles(target,vertex,offset,first,count,pipeline,state);
    },
    async snapshotTexture2D(...args) {
      return {...await graphics.snapshotTexture2D(...args),device:graphics.deviceId};
    },
  };
  const snapshots=createDxgiSnapshotRegistry({
    ...device,
    async snapshotTexture2D(handle,serial,alphaMode) {
      // Snapshot the render target before the guest can write again. Retain
      // a transferable bitmap for Canvas-only subtrees and device loss.
      const snapshot=await device.snapshotTexture2D(handle,serial,alphaMode);
      try {
        const source=graphics.freezeCompositionTexture(handle);
        return {...snapshot,source:{...source,bitmap:snapshot.bitmap,opaque:alphaMode==='opaque'}};
      } catch (error) {
        snapshot.bitmap.close();
        throw error;
      }
    },
  });
  const statusWord=new Uint32Array(new SharedArrayBuffer(4));
  const processes=bindDxgiProcesses(device,{snapshots,shaderService,
    async decodeBlocks(bc,level) {
      if (!decoder) {
        const {instance}=await WebAssembly.instantiateStreaming(fetch(new URL("d3d9-dxt.wasm",base)));
        decoder=wineDxtDecoder(instance);
      }
      return decoder(bc,level);
    },
    didCreateVertexBuffer(){},readbackFixture:true,windowFixture:true,sampledTextures:true});
  return {gpu,...processes,snapshots,statusWord,dispose(){
    Atomics.store(statusWord,0,0xc0000008);
    void processes.dispose();
    for (const buffer of constantBuffers) buffer?.destroy();
    shaderService.dispose();
    graphics.dispose();
  }};
}
