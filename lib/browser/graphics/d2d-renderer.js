// SPDX-License-Identifier: MIT
// Solid fills and DirectWrite coverage share a premultiplied source-over pass.
const source=`
struct Draw { rect:vec4f, color:vec4f, size:vec2f, masked:u32, origin:u32, uv:vec4f }
@group(0) @binding(0) var<uniform> p:Draw;
@group(0) @binding(1) var coverage:texture_2d<f32>;
@group(0) @binding(2) var filtering:sampler;
@vertex fn vertex(@builtin(vertex_index) i:u32) -> @builtin(position) vec4f {
  let uv=vec2f(f32(i&1u),f32(i>>1u));
  let pos=(p.rect.xy+uv*p.rect.zw)/p.size;
  return vec4f(pos*vec2f(2,-2)+vec2f(-1,1),0,1);
}
@fragment fn pixel(@builtin(position) xy:vec4f) -> @location(0) vec4f {
  if (p.masked==2u) {
    return textureSampleLevel(coverage,filtering,p.uv.xy+((xy.xy-p.rect.xy)/p.rect.zw)*p.uv.zw,0)*p.color.a;
  }
  var alpha=p.color.a;
  if (p.masked!=0u) {
    alpha*=textureLoad(coverage,vec2i(xy.xy-p.rect.xy)+vec2i(i32(p.origin&65535u),i32(p.origin>>16u)),0).r;
  }
  return vec4f(p.color.rgb*alpha,alpha);
}`;

export function decodePaint(bytes,bitmap=false,texture) {
  if (!(bytes instanceof Uint8Array) || bytes.length<32 || bytes.length>65536) return null;
  const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
  const values=Array.from({length:8},(_,i)=>view.getFloat32(i*4,true));
  const [x,y,w,h,...color]=values;
  if (bitmap) {
    const sw=view.getUint32(16,true),sh=view.getUint32(20,true),mode=view.getUint32(28,true);
    const opacity=values[6];
    // Bit 8 adds a normalized source rectangle. The original layout
    // continues to address the complete bitmap.
    const offset=mode&256 ? 48 : 32;
    if (texture) {
      if (bytes.length!==48 || mode<256 || mode>261 || sw!==texture.width || sh!==texture.height ||
          !texture.gpuTexture) return null;
    } else if (sw*sh*4!==bytes.length-offset || (offset===32 ? mode>1 : mode>261)) return null;
    if (!sw || !sh || sw>2048 || sh>2048 ||
        !(opacity>=0 && opacity<=1) || !(w>0 && h>0) ||
        ![x,y,w,h].every(v=>Math.abs(v)<=65536)) return null;
    const uv=offset===32 ? [0,0,1,1] : Array.from({length:4},(_,i)=>view.getFloat32(32+4*i,true));
    if (!uv.every(n=>Math.abs(n)<=65536)) return null;
    if (texture) return {values:[x,y,w,h,1,1,1,opacity],mask:bytes.subarray(48),
      bitmap:{sw,sh,mode:mode&1,copy:!!(mode&2),invert:!!(mode&4),uv,texture:texture.gpuTexture}};
    return {values:[x,y,w,h,1,1,1,opacity],mask:bytes.subarray(offset),
      bitmap:offset===32 ? {sw,sh,mode} : {sw,sh,mode:mode&1,copy:!!(mode&2),...(mode&4 ? {invert:true} : {}),uv}};
  }
  if (!values.every(Number.isFinite) || !(w>0 && h>0) ||
      values.slice(0,4).some(v=>Math.abs(v)>65536) || color.some(v=>v<0 || v>1)) return null;
  const mask=bytes.subarray(32);
  if (mask.length && (![x,y,w,h].every(Number.isInteger) || w*h!==mask.length || w>2048 || h>2048)) return null;
  return {values,mask};
}

export function createPaintRenderer(device) {
  const module=device.createShaderModule({code:source});
  const over={srcFactor:'one',dstFactor:'one-minus-src-alpha'};
  function createPipeline(layout,blend) {
    return device.createRenderPipeline({
      layout,vertex:{module,entryPoint:'vertex'},primitive:{topology:'triangle-strip'},
      fragment:{module,entryPoint:'pixel',targets:[{format:'bgra8unorm',blend}]},
    });
  }
  const pipeline=createPipeline('auto',{color:over,alpha:over});
  // D2D1_COMPOSITE_MODE_MASK_INVERT: (1-D)*S + (1-Sa)*D, retaining Da.
  const invert={color:{srcFactor:'one-minus-dst',dstFactor:'one-minus-src-alpha'},
    alpha:{srcFactor:'zero',dstFactor:'one'}};
  let copyPipeline,invertPipeline;
  const buffer=device.createBuffer({size:64,usage:GPUBufferUsage.UNIFORM|GPUBufferUsage.COPY_DST});
  // A run is reusable across colors and integer origin changes. Compare
  // coverage bytes on hash collisions. At most 128 x 64 KiB of masks.
  const cache=new Map();
  const samplers=['nearest','linear'].map(filter=>device.createSampler({minFilter:filter,magFilter:filter}));
  function bind(texture,bitmap) {
    const selected=bitmap?.invert ? invertPipeline??=createPipeline('auto',invert)
      : bitmap?.copy ? copyPipeline??=createPipeline('auto') : pipeline;
    const group=device.createBindGroup({layout:selected.getBindGroupLayout(0),
      entries:[{binding:0,resource:{buffer}},{binding:1,resource:texture.createView()},{binding:2,resource:samplers[bitmap?.mode??0]}]});
    return {texture,group,pipeline:selected};
  }
  function allocate(w,h,bitmap) {
    const texture=device.createTexture({size:[w,h],format:bitmap?'bgra8unorm':'r8unorm',
      usage:GPUTextureUsage.COPY_DST|GPUTextureUsage.TEXTURE_BINDING});
    return bind(texture,bitmap);
  }
  // Retain only the binding. Each sample observes the latest queued writes
  // to the live texture, even when a bitmap render target is reused.
  const samples=new WeakMap();
  function sample(bitmap) {
    let slots=samples.get(bitmap.texture);
    if (!slots) samples.set(bitmap.texture,slots=[]);
    const key=bitmap.mode+(bitmap.copy?2:bitmap.invert?4:0);
    return slots[key]??={slot:bind(bitmap.texture,bitmap),offset:0};
  }
  // Coverage uses integer textureLoad, so adjacent runs need no padding.
  // Submitted draws precede later writes to the same shelf on the queue.
  let atlas,x=0,y=0,row=0;
  function place(w,h) {
    atlas??=allocate(1024,1024);
    if (x+w>1024) { x=0; y+=row; row=0; }
    if (y+h>1024) {
      for (const [key,entry] of cache) if (entry.slot===atlas) cache.delete(key);
      x=y=row=0;
    }
    const origin=[x,y];
    x+=w;
    row=Math.max(row,h);
    return origin;
  }
  function evict(key) {
    const {slot}=cache.get(key);
    if (slot!==atlas) slot.texture.destroy();
    cache.delete(key);
  }
  function binding(w,h,mask,bitmap) {
    let key=0;
    for (const byte of mask) key=Math.imul(key^byte,16777619);
    key=(bitmap ? "image"+bitmap.mode+bitmap.copy+!!bitmap.invert : "mask")+":"+key;
    const old=cache.get(key);
    if (old) {
      if (old.w===w && old.h===h && old.mask.every((b,i)=>b===mask[i])) {
        cache.delete(key);
        cache.set(key,old);
        return old;
      }
      evict(key);
    }
    const packed=!bitmap && w<=1024 && h<=1024;
    const origin=packed ? place(w,h) : [0,0];
    if (cache.size===128) evict(cache.keys().next().value);
    const slot=packed ? atlas : allocate(w,h,bitmap);
    device.queue.writeTexture({texture:slot.texture,origin},mask,{bytesPerRow:bitmap?w*4:w},[w,h]);
    const entry={w,h,mask:mask.slice(),slot,offset:origin[0]+origin[1]*65536};
    cache.set(key,entry);
    return entry;
  }
  const data=new Float32Array(16),words=new Uint32Array(data.buffer);
  let solid;
  const views=new WeakMap();
  return (target,{values,mask,bitmap})=>{
    data.set(values);
    data[8]=target.width;
    data[9]=target.height;
    words[10]=bitmap?2:mask.length?1:0;
    const entry=bitmap?.texture ? sample(bitmap)
      : bitmap ? binding(bitmap.sw,bitmap.sh,mask,bitmap)
      : mask.length ? binding(values[2],values[3],mask)
      : solid??={slot:allocate(1,1),offset:0};
    const group=entry.slot.group;
    words[11]=entry.offset;
    if (bitmap) data.set(bitmap.uv ?? [0,0,1,1],12);
    let view=views.get(target.gpuTexture);
    if (!view) views.set(target.gpuTexture,view=target.gpuTexture.createView());
    device.queue.writeBuffer(buffer,0,data);
    const encoder=device.createCommandEncoder();
    const pass=encoder.beginRenderPass({colorAttachments:[{
      view,loadOp:'load',storeOp:'store',
    }]});
    pass.setPipeline(entry.slot.pipeline);
    pass.setBindGroup(0,group);
    pass.draw(4);
    pass.end();
    device.queue.submit([encoder.finish({label:bitmap?'Execute D2D bitmap':mask.length?'Execute glyph mask':'Execute D2D fill'})]);
  };
}
