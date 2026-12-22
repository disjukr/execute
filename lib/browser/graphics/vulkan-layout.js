// SPDX-License-Identifier: MIT
import {manualAddress} from "./spirv/sample.js";
// WebGPU §25.19. These are conditional on the feature being enabled
// on the logical device. Never add them to the static format table.
const extraStorage=new Set([
  "r8unorm","r8snorm","r8uint","r8sint","rg8unorm","rg8snorm","rg8uint","rg8sint",
  "r16uint","r16sint","r16float","rg16uint","rg16sint","rg16float",
  "rgb10a2uint","rgb10a2unorm","rg11b10ufloat",
]);
export function tierOneFormat(format,caps,storage,color,blend) {
  if (extraStorage.has(format)) caps|=storage;
  if (/^r(g|gba)?8snorm$/.test(format)) caps|=color|blend;
  return caps;
}

// A Vulkan clear covers the whole mip of a volume, regardless of layerCount.
// WebGPU cannot attach a 1D texture or a 2D view of a volume. Let the render
// pass convert the clear value to the exact format, then replicate the slice.
export function clearSlices(ex,img,mip,clearValue) {
  const width=Math.max(1,img.width>>mip),height=Math.max(1,img.height>>mip);
  const depth=Math.max(1,img.depth>>mip);
  const slice=ex.dev.createTexture({size:[width,height],format:img.format,label:"Vulkan clear slice",
    usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
  ex.scratch.push(slice);
  ex.enc.beginRenderPass({colorAttachments:[{
    view:slice.createView(),loadOp:"clear",storeOp:"store",clearValue,
  }]}).end();
  for (let z=0;z<depth;z++) ex.enc.copyTextureToTexture({texture:slice},
    {texture:img.tex,mipLevel:mip,origin:[0,0,z]},[width,height,1]);
}

// A Vulkan push constant range does not consume a descriptor set. When all
// WebGPU groups are occupied, put the dynamic uniform after the descriptors
// of one set. All stages must choose the same binding, including stages that
// don't reference any of the other descriptors in that set.
export function pushSlot(layouts,limits) {
  if (layouts.length<limits.maxBindGroups) return;
  return freeSlot(layouts,limits);
}

function freeSlot(layouts,limits) {
  let best;
  for (const [group,layout] of layouts.entries()) {
    let binding=0;
    for (const [number,desc] of layout?.bindings??[]) {
      const arr=layout.arrays?.[number];
      binding=Math.max(binding,arr ? arr.base+2*desc.count : 2*(number+1));
    }
    if (binding<limits.maxBindingsPerBindGroup && (!best || best.binding>binding))
      best={group,binding};
  }
  if (!best) throw Error("No spare WebGPU binding for Vulkan pipeline resources");
  return best;
}

// A Vulkan pipeline can have more descriptor sets than WebGPU bind groups.
// Lay out each binding once across all stages. Reserve two consecutive
// slots per element for a texture/sampler or a texel buffer and its bounds.
const plans=new WeakMap();
export function descriptorPlan(conn,ids) {
  const {maxBindGroups,maxBindingsPerBindGroup}=conn.dev.limits;
  if (ids.length<=maxBindGroups) return;
  if (plans.has(ids)) return plans.get(ids);
  const layouts=Array.from({length:maxBindGroups},()=>({
    bindings:new Map(),dynamic:[],arrays:{},sources:[],size:0,
  }));
  const descriptors=[],descriptorMap={},arrays={};
  for (const [set,id] of ids.entries()) {
    const layout=id && conn.get(id,"setLayout");
    for (const binding of layout?.order??[]) {
      const desc=layout.bindings.get(binding);
      descriptors.push({set,binding,desc,dynamic:layout.dynamic});
    }
  }
  // Place large arrays first, and preserve Vulkan's order for equal sizes.
  descriptors.sort((a,b)=>b.desc.count-a.desc.count);
  for (const {set,binding,desc,dynamic} of descriptors) {
    const target=layouts.reduce((a,b)=>a.size<=b.size?a:b);
    const group=layouts.indexOf(target),slot=target.size;
    target.size+=Math.max(1,desc.count);
    if (2*target.size>maxBindingsPerBindGroup)
      throw Error("Vulkan descriptors exceed WebGPU's binding space");
    descriptorMap[set+"."+binding]={set:group,binding:slot};
    target.bindings.set(slot,desc);
    if (desc.count>1)
      arrays[group+"."+slot]=target.arrays[slot]={base:slot*2,count:desc.count};
    const offset=dynamic.indexOf(binding+":0");
    target.sources.push({set,binding,slot,count:desc.count,offset});
    if (offset>=0) for (let i=0;i<desc.count;i++) target.dynamic.push(slot+":"+i);
  }
  const plan={layouts,descriptorMap,arrays};
  plans.set(ids,plan);
  return plan;
}

// Snapshot the currently bound descriptors, including partial rebinds and
// dynamic offsets, for this draw or dispatch. Do not change guest state.
export function packedDescriptors(plan,state,dkey) {
  const sets=[],dyn=[];
  for (const layout of plan.layouts) {
    const desc=new Map(),offsets=[];
    for (const {set,binding,slot,count,offset} of layout.sources) {
      const from=state.sets[set]?.desc;
      for (let i=0;i<count;i++) {
        const value=from?.get(dkey(binding,i));
        if (value) desc.set(dkey(slot,i),value);
        if (offset>=0) offsets.push(state.dyn[set]?.[offset+i]??0);
      }
    }
    sets.push({layout,desc,cache:new Map()});
    dyn.push(offsets);
  }
  return {...state,sets,dyn};
}

// Non-descriptor inputs to the translated shader (e.g. its physical
// address table) share a regular set, including four-set pipelines.
export function shaderSlots(conn,ids,opts) {
  const limits=conn.dev.limits;
  if (!ids.length) {
    opts.pushGroup=1;
    opts.internalSlot={group:0,binding:0};
    return;
  }
  const plan=descriptorPlan(conn,ids);
  if (plan) {
    opts.descriptorMap=plan.descriptorMap;
    opts.arrays=plan.arrays;
  }
  const layouts=plan?.layouts??ids.map(id=>conn.objs.get(id));
  opts.pushSlot=pushSlot(layouts,limits);
  const {group,binding}=opts.pushSlot??freeSlot(layouts,limits);
  opts.internalSlot={group,binding:binding+(opts.pushSlot?1:0)};
}

export function refineLayout(entries,stages,set) {
  let visibility=0,slot;
  for (const {stage,res} of stages) {
    for (const b of res.internal??[]) {
      if (b.group!==set) continue;
      const prev=entries.find(e=>e.binding===b.wgslBinding);
      if (prev) {
        if (prev.internal!==b.internal) throw Error("Incompatible internal shader resources");
        prev.visibility|=stage;
        if (b.kind==="storage") prev.buffer.type="storage";
      } else entries.push({binding:b.wgslBinding,visibility:stage,internal:b.internal,
        ...(b.texture?{texture:b.texture}:{buffer:{type:b.kind}})});
    }
    // A depth texture may be read with comparison and regular samplers
    // in the same stage. WebGPU restricts the latter to non-filtering.
    for (const b of res.bindings??[]) if (b.nonFiltering && b.group===set) {
      const entry=entries.find(e=>e.binding===b.wgslBinding);
      if (entry?.sampler) entry.sampler={type:"non-filtering"};
    }
    if (res.pushConstantSize && res.pushSlot?.group===set) {
      visibility|=stage;
      slot=res.pushSlot;
    }
  }
  if (!slot) return;
  entries.push({binding:slot.binding,visibility,packedPush:true,buffer:{type:"uniform",hasDynamicOffset:true}});
}

export function logicState(conn,msg,vkFormat) {
  if (!msg.colorBlendState?.logicOpEnable) return;
  const sp=msg.renderPass && conn.objs.get(msg.renderPass)?.subpasses?.[msg.subpass||0];
  const formats=sp?sp.colorFormats:msg.rendering?.colorAttachmentFormats?.map(f=>f?vkFormat(f)?.tex:null);
  if (!formats) throw Error("Missing render target formats for logic operations");
  return {op:msg.colorBlendState.logicOp,formats,samples:msg.multisampleState?.rasterizationSamples||1};
}

// Integer and non-comparison depth samples always use the sampler's
// descriptor in the generated code. A pipeline without that state is
// only a template. Its shader modules still go through WGSL validation.
export function needsSamplerState(stages) {
  return stages.some(st=>st.res.fetchSamplers?.some(s=>s.required));
}

// Only specialize samplers that need manual texel access. Strip Vulkan
// handles from the cache key, so identical settings share a pipeline.
export function fetchSamplers(conn,stages,sets,dkey) {
  let values;
  for (const {res} of stages) for (const {key,set:s,binding:b,arrayIndex:i,required} of res.fetchSamplers??[]) {
    const set=sets[s];
    const id=set?.desc.get(dkey(b,i))?.sampler || set?.layout.bindings.get(b)?.immutable?.[i];
    if (!id) continue;
    const desc=conn.get(id,"sampler").state;
    if (!required && !manualAddress(desc)) continue;
    const {op,id:handle,...state}=desc;
    (values??={})[key]=state;
  }
  return values;
}

// Cache only for the current submit. The upload buffer belongs to that
// submit and must never be retained in a persistent Vulkan descriptor set.
export function bindPacked(ex,slot,set,overrides,offsets) {
  if (slot.dynIdx.includes(-1)) {
    if (ex.pushOffVer!==ex.pushVer || ex.pushOff<0) {
      ex.pushOff=ex.up.alloc(ex.push,256,256);
      ex.pushOffVer=ex.pushVer;
    }
    offsets[slot.dynIdx.indexOf(-1)]=ex.pushOff;
  }
  if (slot.entries.some(e=>e.internal)) overrides??=new Map();
  const cache=ex.packedGroups??=new Map();
  let group=cache.get(set);
  if (!group) cache.set(set,group=new Map());
  if (!overrides && group.has(slot.key)) return group.get(slot.key);
  const desc=set??{desc:new Map(),layout:{bindings:new Map()}};
  const result=ex.c.bindGroup(desc,{...slot,pushBuffer:ex.up.buf,internal:ex.internal},overrides??new Map());
  if (!overrides) group.set(slot.key,result);
  return result;
}

// WebGPU forbids buffer-to-texture copies to depth32float and depth24plus.
// Use a depth-only pass so even a transfer from GPU-written memory observes
// the preceding commands, without a round trip to the CPU.
function uploadDepth(ex,buffer,target,base,pitch,rows,width,height,count,bytes) {
  const {texture,mipLevel,origin:[x,y,z]}=target;
  const format=texture.format;
  const cache=ex.c.depthUploads??=new Map();
  const key=format+":"+bytes;
  let pipe=cache.get(key);
  if (!pipe) {
    const value=bytes===2 ? "f32((v >> ((addr & 2u)*8u)) & 65535u)/65535.0" :
      format.startsWith("depth24") ? "f32(v & 16777215u)/16777215.0" : "bitcast<f32>(v)";
    const module=ex.dev.createShaderModule({label:"Vulkan depth upload",code:`
      @group(0) @binding(0) var<storage,read> src: array<u32>;
      @group(0) @binding(1) var<uniform> u: vec4u;
      @vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {
        return vec4f(vec2f(f32((i << 1u) & 2u),f32(i & 2u))*2.0-1.0,0.0,1.0);
      }
      @fragment fn fs(@builtin(position) p: vec4f) -> @builtin(frag_depth) f32 {
        let pos=vec2u(p.xy)-u.xy;
        let addr=u.z+pos.y*u.w+pos.x*${bytes}u;
        let v=src[addr>>2u];
        return ${value};
      }`});
    pipe=ex.dev.createRenderPipeline({label:"Vulkan depth upload",layout:"auto",
      vertex:{module,entryPoint:"vs"},fragment:{module,entryPoint:"fs",targets:[]},
      depthStencil:{format,depthWriteEnabled:true,depthCompare:"always"}});
    cache.set(key,pipe);
  }
  const align=ex.dev.limits.minStorageBufferOffsetAlignment;
  for (let i=0;i<count;i++) {
    const start=base+i*pitch*rows,offset=Math.floor(start/align)*align;
    const size=Math.ceil((start-offset+(height-1)*pitch+width*bytes)/4)*4;
    const params=new Uint32Array([x,y,start-offset,pitch]);
    const uniform=ex.up.alloc(new Uint8Array(params.buffer),256);
    const bg=ex.dev.createBindGroup({layout:pipe.getBindGroupLayout(0),entries:[
      {binding:0,resource:{buffer,offset,size}},
      {binding:1,resource:{buffer:ex.up.buf,offset:uniform,size:16}},
    ]});
    const view=texture.createView({dimension:"2d",baseArrayLayer:z+i,arrayLayerCount:1,
      baseMipLevel:mipLevel,mipLevelCount:1});
    const pass=ex.enc.beginRenderPass({colorAttachments:[],depthStencilAttachment:{
      view,depthLoadOp:"load",depthStoreOp:"store",stencilReadOnly:true,
    }});
    pass.setPipeline(pipe);
    pass.setBindGroup(0,bg);
    pass.setScissorRect(x,y,width,height);
    pass.draw(3);
    pass.end();
  }
}

// WebGPU requires a whole subresource for depth/stencil copies. Repack
// tightly spaced Vulkan rows in an aligned buffer using the same encoder,
// so they observe earlier GPU writes in this submission.
export function copyDepthRows(ex,buffer,texture,base,rowLength,rows,width,height,count,format,toImage) {
  const stencil=texture.aspect==="stencil-only" || texture.texture.format==="stencil8";
  const bpp=stencil ? 1 : format===124 || format===128 ? 2 : 4;
  const pitch=rowLength*bpp,bytes=width*bpp;
  if (toImage && !stencil) return uploadDepth(ex,buffer,texture,base,pitch,rows,width,height,count,bpp);
  const aligned=Math.ceil(bytes/256)*256;
  const scratch=ex.dev.createBuffer({label:"Vulkan depth rows",size:aligned*height*count,
    usage:GPUBufferUsage.COPY_SRC|GPUBufferUsage.COPY_DST|GPUBufferUsage.STORAGE});
  ex.scratch.push(scratch);
  const layout={buffer:scratch,bytesPerRow:aligned,rowsPerImage:height};
  const extent=[width,height,count];
  if (!toImage) ex.enc.copyTextureToBuffer(texture,layout,extent);
  for (let layer=0;layer<count;layer++) for(let row=0;row<height;row++) {
    const tight=base+(layer*rows+row)*pitch;
    const padded=(layer*height+row)*aligned;
    const args=toImage ? [buffer,tight,scratch,padded,bytes] : [scratch,padded,buffer,tight,bytes];
    if ((tight|bytes)&3) ex.byteCopy(...args,false);
    else ex.enc.copyBufferToBuffer(...args);
  }
  if (toImage) ex.enc.copyBufferToTexture(layout,texture,extent);
}
