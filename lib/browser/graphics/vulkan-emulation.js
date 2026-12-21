// SPDX-License-Identifier: MIT
import {drawPrimitives,updateViewports} from "./vulkan-primitives.js";
import {packedDescriptors} from "./vulkan-layout.js";
// WebGPU has no address space shared by buffers. Gather the buffers whose
// addresses were requested into a device-local storage binding for this
// command, then scatter writes in command order. Ordinary shaders never
// allocate this buffer and no GPU data needs to cross back to JS.
function gatherAddresses(ex) {
  const refs=[];
  for (const [id,b] of ex.c.objs) if (b.t==="buffer" && b.addressed)
    refs.push({id,buf:b.buf,bytes:b.size,size:Math.ceil(b.size/4)*4});
  refs.sort((a,b)=>a.id-b.id);
  const table=new Uint32Array(2+3*refs.length);
  table[1]=refs.length;
  let size=table.byteLength;
  for (const [i,ref] of refs.entries()) {
    ref.offset=size;
    table.set([ref.id,size/4,ref.bytes],2+3*i);
    size+=ref.size;
  }
  if (size>ex.dev.limits.maxStorageBufferBindingSize)
    throw Error("Vulkan address space exceeds the WebGPU storage binding size");
  const {COPY_SRC,COPY_DST,STORAGE}=GPUBufferUsage;
  const buffer=ex.dev.createBuffer({size,usage:COPY_SRC|COPY_DST|STORAGE,label:"Vulkan device address space"});
  ex.scratch.push(buffer);
  ex.dev.queue.writeBuffer(buffer,0,table);
  for (const r of refs) ex.enc.copyBufferToBuffer(r.buf,0,buffer,r.offset,r.size);
  ex.internal.addresses={buffer};
  return ()=>{
    for (const r of refs) ex.enc.copyBufferToBuffer(buffer,r.offset,r.buf,0,r.size);
  };
}

// WebGPU disallows copying a multisampled texture. A sample-frequency
// fullscreen pass preserves each sample instead of resolving the image.
function copySamples(ex,view,target,samples,sampleType) {
  const scalar=sampleType==="uint"?"u32":sampleType==="sint"?"i32":"f32";
  const cache=ex.c.sampleCopies??=new Map(), key=view.tex+":"+samples;
  let pipeline=cache.get(key);
  if (!pipeline) {
    const module=ex.dev.createShaderModule({code:[
      "@group(0) @binding(0) var src:texture_multisampled_2d<"+scalar+">;",
      "@vertex fn vs(@builtin(vertex_index) i:u32)->@builtin(position) vec4f {",
      "  return vec4f(f32(i & 1u)*4.0-1.0,f32(i & 2u)*2.0-1.0,0.0,1.0);",
      "}",
      "@fragment fn fs(@builtin(position) p:vec4f, @builtin(sample_index) i:u32)->@location(0) vec4<"+scalar+"> {",
      "  return textureLoad(src,vec2i(p.xy),i);",
      "}",
    ].join("\n")});
    pipeline=ex.dev.createRenderPipeline({layout:"auto",vertex:{module,entryPoint:"vs"},
      fragment:{module,entryPoint:"fs",targets:[{format:view.tex}]},multisample:{count:samples}});
    cache.set(key,pipeline);
  }
  const input=ex.c.viewFor(view,"att");
  const bg=ex.dev.createBindGroup({layout:pipeline.getBindGroupLayout(0),entries:[{binding:0,resource:input}]});
  const pass=ex.enc.beginRenderPass({colorAttachments:[{view:target,loadOp:"clear",storeOp:"store"}]});
  pass.setPipeline(pipeline);
  pass.setBindGroup(0,bg);
  pass.draw(3);
  pass.end();
}

function snapshotColor(ex,b) {
  const rp=ex.rp;
  const attachment=rp.pass.subpasses[rp.subpass].colors[b.location];
  const v=ex.c.get(rp.fb.views[attachment],"imageView");
  const samples=v.image.samples||1;
  const mipLevel=v.range.baseMipLevel;
  const size=[Math.max(1,v.image.width>>mipLevel),Math.max(1,v.image.height>>mipLevel)];
  const {COPY_DST,TEXTURE_BINDING,RENDER_ATTACHMENT}=GPUTextureUsage;
  // Reuse the snapshot between primitives. Copies and draws are sequenced
  // on one encoder, so each update observes the preceding color writes.
  const copies=ex.logicCopies??=new Map();
  let texture=copies.get(v);
  if (!texture) {
    texture=ex.dev.createTexture({format:v.tex,size,sampleCount:samples,
      usage:TEXTURE_BINDING|(samples>1?RENDER_ATTACHMENT:COPY_DST),label:"Vulkan logic destination"});
    copies.set(v,texture);
    ex.scratch.push(texture);
  }
  const target=texture.createView();
  if (samples>1) copySamples(ex,v,target,samples,b.texture.sampleType);
  else ex.enc.copyTextureToTexture({texture:v.image.tex,mipLevel,origin:[0,0,v.range.baseArrayLayer]},
    {texture},size);
  ex.internal[b.internal]=target;
}

// Vulkan permits zero framebuffer attachments. This temporary plane gives
// WebGPU the rasterization extent, including when the render area is smaller.
export function attachRasterExtent(ex,desc,rp,sp) {
  const texture=ex.dev.createTexture({size:[rp.width,rp.height],sampleCount:sp.samples,
    format:"depth16unorm",usage:GPUTextureUsage.RENDER_ATTACHMENT,label:"Vulkan attachmentless pass"});
  ex.scratch.push(texture);
  desc.depthStencilAttachment={view:texture.createView(),depthLoadOp:"clear",depthClearValue:1,depthStoreOp:"discard"};
}

// Preserve the selected mip and layer range. All copies stay on the GPU
// in the same command encoder as the dispatch or draw that updates them.
function atomicImages(ex,bindings,sets) {
  const views=new Map();
  for (const b of bindings) {
    if (!b.atomicImage || ex.internal[b.internal]) continue;
    const id=sets[b.set]?.desc.get(ex.dkey(b.binding,b.arrayIndex??0))?.imageView;
    const v=ex.c.get(id,"imageView");
    if (views.has(v)) {
      ex.internal[b.internal]=views.get(v).binding;
      continue;
    }
    const texture=v.image.tex,mipLevel=v.range.baseMipLevel||0;
    if (texture.sampleCount!==1 || !["r32uint","r32sint"].includes(v.tex))
      throw Error("Unsupported atomic image view "+v.tex);
    const volume=texture.dimension==="3d";
    const z=volume?0:v.range.baseArrayLayer||0;
    const width=Math.max(1,texture.width>>mipLevel),height=Math.max(1,texture.height>>mipLevel);
    const depth=volume?Math.max(1,texture.depthOrArrayLayers>>mipLevel):
      Math.min(texture.depthOrArrayLayers-z,v.range.layerCount||1);
    const bytesPerRow=Math.ceil(width/64)*256;
    const {STORAGE,COPY_DST,COPY_SRC}=GPUBufferUsage;
    const size=16+bytesPerRow*height*depth;
    if (size>ex.dev.limits.maxStorageBufferBindingSize) throw Error("Atomic image exceeds WebGPU storage binding size");
    const buffer=ex.dev.createBuffer({size,usage:STORAGE|COPY_DST|COPY_SRC,label:"Vulkan image atomics"});
    ex.scratch.push(buffer);
    ex.dev.queue.writeBuffer(buffer,0,new Uint32Array([width,height,depth,bytesPerRow/4]));
    const source={texture,mipLevel,origin:[0,0,z]},dest={buffer,offset:16,bytesPerRow,rowsPerImage:height};
    const extent=[width,height,depth];
    ex.enc.copyTextureToBuffer(source,dest,extent);
    const binding=ex.internal[b.internal]={buffer};
    views.set(v,{binding,source,dest,extent});
  }
  return ()=>{
    for (const {source,dest,extent} of views.values()) ex.enc.copyBufferToTexture(dest,source,extent);
  };
}

function runWithResources(ex,k,draw,bindings) {
  ex.endPass();
  ex.internal={};
  const scatter=[];
  if (bindings.some(b=>b.internal==="addresses")) {
    const store=gatherAddresses(ex);
    if (bindings.some(b=>b.internal==="addresses" && b.kind==="storage")) scatter.push(store);
  }
  if (bindings.some(b=>b.atomicImage)) scatter.push(atomicImages(ex,bindings,(draw?ex.gfx:ex.comp).sets));
  for (const b of bindings) if (b.texture) snapshotColor(ex,b);
  if (draw && ex.gfx.pipeline.preRaster) drawPrimitives(ex,k,ex.gfx.pipeline);
  else {
    if (draw) ex.beginSubpass(true);
    ex.run(k);
  }
  if (scatter.length) {
    ex.endPass();
    for (const store of scatter) store();
    if (draw) ex.beginSubpass(true);
  }
  ex.internal=undefined;
}

// Expanded stages allocate records per invocation. Their indirect arguments
// can be produced by a dispatch earlier in this very submit. Finish the
// prefix before reading just those records, preserving all Vulkan state.
// The connection keeps subsequent messages queued until encoding resumes.
async function indirect(ex,k) {
  const n=k.drawCount??1;
  if (!n) return;
  const indexed=k.c==="vkCmdDrawIndexedIndirect";
  const bytes=indexed?20:16,stride=k.stride||bytes,offset=k.offset||0;
  const buffer=ex.buffer(k.buffer),size=(n-1)*stride+bytes;
  if (!Number.isSafeInteger(size) || offset<0 || offset+size>buffer.size || offset%4 ||
      stride<bytes || stride%4) throw Error("Invalid Vulkan indirect draw range");
  const result=ex.dev.createBuffer({size,usage:GPUBufferUsage.MAP_READ|GPUBufferUsage.COPY_DST});
  let args;
  try {
    ex.endPass();
    ex.enc.copyBufferToBuffer(buffer.buf,offset,result,0,size);
    ex.up.buf.unmap();
    ex.dev.queue.submit([ex.enc.finish()]);
    ex.up.buf.destroy();
    await result.mapAsync(GPUMapMode.READ);
    args=new Uint32Array(result.getMappedRange().slice(0));
  } finally {
    result.destroy();
  }
  ex.resumeSubmit();
  ex.beginSubpass(true);
  for (let i=0;i<n;i++) {
    const j=i*stride/4;
    const draw=indexed ?
      {c:"vkCmdDrawIndexed",indexCount:args[j],instanceCount:args[j+1],firstIndex:args[j+2],
        vertexOffset:args[j+3]|0,firstInstance:args[j+4]} :
      {c:"vkCmdDraw",vertexCount:args[j],instanceCount:args[j+1],firstVertex:args[j+2],firstInstance:args[j+3]};
    executeCommand(ex,{...draw,drawIndex:i});
  }
}

export function executeCommand(ex,k) {
  if (k.viewports || k.scissors) updateViewports(ex,k);
  const draw=k.c.startsWith("vkCmdDraw"),dispatch=k.c.startsWith("vkCmdDispatch");
  if (!draw && !dispatch) return ex.run(k);
  const key=draw?"gfx":"comp",state=ex[key],p=state.pipeline;
  if (!p?.layout.plan) return executeBound(ex,k,draw,p);
  ex[key]=packedDescriptors(p.layout.plan,state,ex.dkey);
  try { return executeBound(ex,k,draw,p); }
  finally { ex[key]=state; }
}

function executeBound(ex,k,draw,p) {
  if (!p?.stages.some(st=>st.res.internal)) return ex.run(k);
  if (draw && ex.passKind!=="render") throw Error("Draw outside render pass");
  if (!draw && ex.passKind==="render") throw Error("Dispatch inside render pass");
  if (ex.activeQuery!==undefined) throw Error("Cannot split a Vulkan occlusion query");
  if (k.c==="vkCmdDrawIndirect" || k.c==="vkCmdDrawIndexedIndirect") return indirect(ex,k);
  const bindings=p.stages.flatMap(st=>st.res.internal??[]);
  if (p.preRaster) for (const pipeline of p.preRaster.pipelines)
    bindings.push(...(pipeline.stage.res.internal??[]));
  if (draw && bindings.some(b=>b.texture) && (k.c==="vkCmdDraw" || k.c==="vkCmdDrawIndexed")) {
    const indexed=k.c==="vkCmdDrawIndexed";
    const first=indexed?"firstIndex":"firstVertex", count=indexed?"indexCount":"vertexCount";
    const n=[1,2,0,3][p.msg.inputAssemblyState?.topology??p.topology]||k[count];
    for (let i=0;i<(k.instanceCount??1);i++) for (let j=0;j+n<=k[count] && n;j+=n) {
      runWithResources(ex,{...k,[first]:(k[first]||0)+j,[count]:n,
        firstInstance:(k.firstInstance||0)+i,instanceCount:1},true,bindings);
    }
    return;
  }
  runWithResources(ex,k,draw,bindings);
}
