// SPDX-License-Identifier: MIT
// Solid fills and DirectWrite coverage share a premultiplied source-over pass.
const source=`
struct Draw { rect:vec4f, color:vec4f, size:vec2f, masked:u32, pad:u32 }
@group(0) @binding(0) var<uniform> p:Draw;
@group(0) @binding(1) var coverage:texture_2d<f32>;
@vertex fn vertex(@builtin(vertex_index) i:u32) -> @builtin(position) vec4f {
  let uv=vec2f(f32(i&1u),f32(i>>1u));
  let pos=(p.rect.xy+uv*p.rect.zw)/p.size;
  return vec4f(pos*vec2f(2,-2)+vec2f(-1,1),0,1);
}
@fragment fn pixel(@builtin(position) xy:vec4f) -> @location(0) vec4f {
  var alpha=p.color.a;
  if (p.masked!=0u) {
    alpha*=textureLoad(coverage,vec2i(xy.xy-p.rect.xy),0).r;
  }
  return vec4f(p.color.rgb*alpha,alpha);
}`;

export function decodePaint(bytes) {
  if (!(bytes instanceof Uint8Array) || bytes.length<32 || bytes.length>65536) return null;
  const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
  const values=Array.from({length:8},(_,i)=>view.getFloat32(i*4,true));
  const [x,y,w,h,...color]=values;
  if (!values.every(Number.isFinite) || !(w>0 && h>0) ||
      values.slice(0,4).some(v=>Math.abs(v)>65536) || color.some(v=>v<0 || v>1)) return null;
  const mask=bytes.subarray(32);
  if (mask.length && (![x,y,w,h].every(Number.isInteger) || w*h!==mask.length || w>2048 || h>2048)) return null;
  return {values,mask};
}

export function createPaintRenderer(device) {
  const module=device.createShaderModule({code:source});
  const over={srcFactor:'one',dstFactor:'one-minus-src-alpha'};
  const pipeline=device.createRenderPipeline({
    layout:'auto',vertex:{module,entryPoint:'vertex'},primitive:{topology:'triangle-strip'},
    fragment:{module,entryPoint:'pixel',targets:[{format:'bgra8unorm',blend:{color:over,alpha:over}}]},
  });
  const buffer=device.createBuffer({size:48,usage:GPUBufferUsage.UNIFORM|GPUBufferUsage.COPY_DST});
  // A run is reusable across colors and integer origin changes. Compare
  // coverage bytes on hash collisions. At most 128 x 64 KiB of masks.
  const cache=new Map();
  function binding(w,h,mask) {
    let key=0;
    for (const byte of mask) key=Math.imul(key^byte,16777619);
    const old=cache.get(key);
    if (old) {
      cache.delete(key);
      if (old.w===w && old.h===h && old.mask.every((b,i)=>b===mask[i])) {
        cache.set(key,old);
        return old.group;
      }
      old.texture.destroy();
    }
    if (cache.size===128) {
      const first=cache.keys().next().value;
      cache.get(first).texture.destroy();
      cache.delete(first);
    }
    const texture=device.createTexture({size:[w,h],format:'r8unorm',
      usage:GPUTextureUsage.COPY_DST|GPUTextureUsage.TEXTURE_BINDING});
    device.queue.writeTexture({texture},mask,{bytesPerRow:w},[w,h]);
    const group=device.createBindGroup({layout:pipeline.getBindGroupLayout(0),
      entries:[{binding:0,resource:{buffer}},{binding:1,resource:texture.createView()}]});
    cache.set(key,{w,h,mask:mask.slice(),texture,group});
    return group;
  }
  return (target,{values,mask})=>{
    const data=new Float32Array([...values,target.width,target.height,0,0]);
    new Uint32Array(data.buffer)[10]=mask.length?1:0;
    const group=mask.length?binding(values[2],values[3],mask):binding(1,1,Uint8Array.of(255));
    device.queue.writeBuffer(buffer,0,data);
    const encoder=device.createCommandEncoder();
    const pass=encoder.beginRenderPass({colorAttachments:[{
      view:target.gpuTexture.createView(),loadOp:'load',storeOp:'store',
    }]});
    pass.setPipeline(pipeline);
    pass.setBindGroup(0,group);
    pass.draw(4);
    pass.end();
    device.queue.submit([encoder.finish({label:mask.length?'Execute glyph mask':'Execute D2D fill'})]);
  };
}
