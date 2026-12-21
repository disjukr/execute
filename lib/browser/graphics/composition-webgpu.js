// SPDX-License-Identifier: MIT
import { decodeCompositionEffect } from './composition-effects.js';

// Fuse only an exact data flow. Extra branches, unknown effects and different
// blend orders must continue through the generic Canvas evaluator.
export function acrylicPlan(effect) {
  let nodes=decodeCompositionEffect(effect);
  // A direct backdrop input and a single-source copy have identical pixels.
  if (nodes?.length===8 && nodes[0].type==='blur' && nodes[0].refs.length===1 && nodes[0].refs[0]===-1)
    nodes=[{type:'composite',mode:10,refs:[-1]},...nodes.map((n,i)=>({...n,
      refs:i===0 ? [0] : n.refs.map(ref=>ref<0 ? ref : ref+1)}))];
  if (nodes?.length!==9) return null;
  const [copy,blur,color,tint,light,lum,tile,opacity,over]=nodes;
  const match=(node,type,...refs)=>node.type===type && node.refs.length===refs.length &&
    refs.every((ref,i)=>node.refs[i]===ref);
  if (!match(copy,'composite',-1) || copy.mode!==10 || !effect.inputs[0].backdrop ||
      !match(blur,'blur',0) || blur.border!==1 || blur.sigma<=0 || blur.sigma>32 ||
      !match(color,'flood') || !match(tint,'blend',1,2) || tint.mode!==22 ||
      !match(light,'flood') || !match(lum,'blend',3,4) || lum.mode!==23 ||
      !match(tile,'border',-2) || !effect.inputs[1]?.bgra || !match(opacity,'opacity',6) ||
      !match(over,'composite',5,7) || over.mode!==0) return null;
  return {sigma:blur.sigma,color:color.color,light:light.color,noise:effect.inputs[1],alpha:opacity.alpha};
}

const shader=`
struct CornerMask { bounds:vec4f, radiusX:vec4f, radiusY:vec4f }
struct Params {
  // Destination rectangle in pixels, target dimensions, opacity and opaque flag (noise strength for effects).
  rect: vec4f,
  viewport: vec4f,
  clip: vec4f,
  tint: vec4f,
  light: vec4f,
  background: vec4f,
  edges: array<CornerMask,3>,
}
@group(0) @binding(0) var<uniform> p: Params;
@group(0) @binding(1) var linearClamp: sampler;
@group(0) @binding(2) var src: texture_2d<f32>;
@group(0) @binding(3) var mask: texture_2d<f32>;
@group(0) @binding(4) var noise: texture_2d<f32>;

struct Vertex {
  @builtin(position) pos: vec4f,
  @location(0) uv: vec2f,
}
@vertex fn quad(@builtin(vertex_index) i:u32) -> Vertex {
  let uv=vec2f(f32(i & 1u),f32(i >> 1u));
  let xy=(p.rect.xy + uv*p.rect.zw)/p.viewport.xy;
  return Vertex(vec4f(xy*vec2f(2,-2)+vec2f(-1,1),0,1),uv);
}
fn cornerAlpha(pos:vec2f,e:CornerMask) -> f32 {
  if (e.bounds.z<=e.bounds.x) {return 1.0;}
  let right=pos.x>(e.bounds.x+e.bounds.z)*0.5;
  let bottom=pos.y>(e.bounds.y+e.bounds.w)*0.5;
  let corner=select(select(0u,1u,right),select(3u,2u,right),bottom);
  let r=vec2f(e.radiusX[corner],e.radiusY[corner]);
  if (min(r.x,r.y)<=0.0) {return 1.0;}
  let inset=min(pos-e.bounds.xy,e.bounds.zw-pos);
  if (any(inset>=r)) {return 1.0;}
  return clamp(0.5+(1.0-length((r-inset)/r))*min(r.x,r.y),0.0,1.0);
}
fn edgeAlpha(pos:vec2f) -> f32 {
  return cornerAlpha(pos,p.edges[0])*cornerAlpha(pos,p.edges[1])*cornerAlpha(pos,p.edges[2]);
}
@fragment fn image(v:Vertex) -> @location(0) vec4f {
  let color=textureSampleLevel(src,linearClamp,v.uv,0);
  return vec4f(color.rgb,select(color.a,1.0,p.viewport.w>0.0))*p.viewport.z*edgeAlpha(v.pos.xy);
}

fn axis(i:u32,n:u32,size:u32,l:u32,h:u32) -> u32 {
  if (i<l) {return i;}
  if (i>=n-h) {return size-(n-i);}
  return l+(i-l)*(size-l-h)/(n-l-h);
}
@fragment fn coverage(v:Vertex) -> @location(0) vec4f {
  let xy=vec2u(v.pos.xy-p.rect.xy);
  let n=vec2u(p.rect.zw);
  let size=textureDimensions(src);
  let inset=vec4u(p.clip);
  let u=axis(xy.x,n.x,size.x,inset.x,inset.z);
  let w=axis(xy.y,n.y,size.y,inset.y,inset.w);
  let alpha=textureLoad(src,vec2u(u,w),0).r*p.tint.a*p.viewport.z*edgeAlpha(v.pos.xy);
  return vec4f(p.tint.rgb*alpha,alpha);
}

// Four bilinear samples cover a 4x4 source box. Keep the skirt inside
// the brush so hard borders extend the last texel throughout the blur.
@fragment fn reduce(v:Vertex) -> @location(0) vec4f {
  let size=vec2f(textureDimensions(src));
  let halfStep=p.clip.zw/p.viewport.xy*0.25;
  var sum=vec4f(0);
  for (var i=0u;i<4u;i++) {
    let direction=vec2f(f32(i & 1u),f32(i >> 1u))*2.0-1.0;
    let xy=clamp(v.uv*p.clip.zw+direction*halfStep,vec2f(0.5),p.clip.zw-0.5)+p.clip.xy;
    sum+=textureSampleLevel(src,linearClamp,xy/size,0);
  }
  let c=sum*0.25;
  return c+p.background*(1.0-c.a);
}
@fragment fn gaussian(v:Vertex) -> @location(0) vec4f {
  let sigma=p.clip.z;
  let delta=p.clip.xy/p.viewport.xy;
  let radius=i32(ceil(3.0*sigma));
  var sum=textureSampleLevel(src,linearClamp,v.uv,0);
  var total=1.0;
  for (var i=1;i<=radius;i++) {
    let k=f32(i);
    let weight=exp(-0.5*k*k/(sigma*sigma));
    sum+=weight*(textureSampleLevel(src,linearClamp,v.uv+k*delta,0)+
                 textureSampleLevel(src,linearClamp,v.uv-k*delta,0));
    total+=2.0*weight;
  }
  return sum/total;
}
fn lum(rgb:vec3f) -> f32 {
  return dot(rgb,vec3f(0.3,0.59,0.11));
}
fn setLum(rgb:vec3f,l:f32) -> vec3f {
  let c=rgb+(l-lum(rgb));
  let lo=min(c.r,min(c.g,c.b));
  let hi=max(c.r,max(c.g,c.b));
  if (lo<0.0) {return l+(c-l)*l/(l-lo);}
  if (hi>1.0) {return l+(c-l)*(1.0-l)/(hi-l);}
  return c;
}
fn blend(dst:vec4f,flood:vec4f,light:bool) -> vec4f {
  let rgb=dst.rgb/max(dst.a,0.000001);
  let mixed=select(setLum(flood.rgb,lum(rgb)),setLum(rgb,lum(flood.rgb)),light);
  return mix(dst,vec4f(mix(flood.rgb,mixed,dst.a),1.0),flood.a);
}
@fragment fn acrylic(v:Vertex) -> @location(0) vec4f {
  let blurred=textureSampleLevel(src,linearClamp,v.uv,0);
  let color=blend(blend(blurred,p.tint,false),p.light,true);
  let xy=vec2u(v.pos.xy-p.rect.xy);
  let grain=textureLoad(noise,xy%textureDimensions(noise),0)*p.viewport.w;
  let coverage=textureLoad(mask,xy,0).a*p.viewport.z*edgeAlpha(v.pos.xy);
  return (grain+color*(1.0-grain.a))*coverage;
}
`;

const format='rgba8unorm';
const stride=256;
const maxDraws=1024;
const maxPixels=16*1024*1024;
const full=(w,h)=>[0,0,w,h];

// Only retain identities for the actual texture contents. Pool slots can
// alternate between an input, a render target and a canvas of the same size.
export function createCompositionUploads(queue) {
  const contents=new WeakMap();
  return {
    overwrite(texture) { contents.delete(texture); },
    // Reserve matches before taking scratch targets. A reordered layer or
    // a new blur pass must not evict another layer's still-live texture.
    reserve(free,wanted) {
      const matches=new Map();
      for (const textures of free.values()) {
        let keep=0;
        for (const texture of textures) {
          const key=contents.get(texture);
          if (key && wanted.has(key) && !matches.has(key)) matches.set(key,texture);
          else textures[keep++]=texture;
        }
        textures.length=keep;
      }
      return matches;
    },
    upload(texture,source,revision) {
      const old=contents.get(texture);
      const {bgra,coverage}=source;
      if (!bgra && !coverage) {
        // Unversioned inputs may change between any two paints.
        if (revision!==undefined && old===revision) return;
        queue.copyExternalImageToTexture({source},{texture,premultipliedAlpha:true},
          [source.width,source.height]);
        if (revision===undefined) contents.delete(texture);
        else contents.set(texture,revision);
        return;
      }
      if (old===source) return;
      const bytes=coverage ?? bgra, previous=coverage ? old?.coverage : old?.bgra;
      const w=coverage ? source.sw : source.width,h=coverage ? source.sh : source.height;
      const pitch=coverage?w:w*4;
      let start=0,end=bytes.length;
      // Immutable snapshots frequently differ by only a few rows. A single
      // contiguous write avoids per-row submissions and preserves row pitch.
      if (previous?.length===end) {
        const aligned=!(bytes.byteOffset%4 || previous.byteOffset%4 || end%4);
        const a=aligned ? new Uint32Array(bytes.buffer,bytes.byteOffset,end/4) : bytes;
        const b=aligned ? new Uint32Array(previous.buffer,previous.byteOffset,end/4) : previous;
        let i=0,j=a.length;
        while (i<j && a[i]===b[i]) i++;
        while (j>i && a[j-1]===b[j-1]) j--;
        start=Math.floor(i*a.BYTES_PER_ELEMENT/pitch)*pitch;
        end=Math.ceil(j*a.BYTES_PER_ELEMENT/pitch)*pitch;
      }
      if (end>start) queue.writeTexture({texture,origin:[0,start/pitch]},bytes.subarray(start,end),
        {bytesPerRow:pitch},[w,(end-start)/pitch]);
      contents.set(texture,source);
    },
  };
}

async function createRenderer(device) {
  const canvas=new OffscreenCanvas(1,1);
  const context=canvas.getContext('webgpu');
  const usage=GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.TEXTURE_BINDING;
  context.configure({device,format,usage,alphaMode:'premultiplied'});
  const module=device.createShaderModule({code:shader});
  const visibility=GPUShaderStage.FRAGMENT;
  const layout=device.createBindGroupLayout({entries:[
    {binding:0,visibility:visibility|GPUShaderStage.VERTEX,buffer:{hasDynamicOffset:true,minBindingSize:240}},
    {binding:1,visibility,sampler:{}},
    ...[2,3,4].map(binding=>({binding,visibility,texture:{}})),
  ]});
  const pipelineLayout=device.createPipelineLayout({bindGroupLayouts:[layout]});
  const over={srcFactor:'one',dstFactor:'one-minus-src-alpha'};
  const pipelines={};
  await Promise.all(['image','coverage','reduce','gaussian','acrylic'].map(async entryPoint=>{
    const blend=entryPoint==='image' || entryPoint==='coverage' || entryPoint==='acrylic' ? {color:over,alpha:over} : undefined;
    pipelines[entryPoint]=await device.createRenderPipelineAsync({
      layout:pipelineLayout,primitive:{topology:'triangle-strip'},
      vertex:{module,entryPoint:'quad'},fragment:{module,entryPoint,targets:[{format,blend}]},
    });
  }));
  const sampler=device.createSampler({magFilter:'linear',minFilter:'linear'});
  const uniforms=device.createBuffer({size:stride*maxDraws,usage:GPUBufferUsage.UNIFORM|GPUBufferUsage.COPY_DST});
  const params=new Float32Array(stride*maxDraws/4);
  // Keep only the previous frame's working set. Queue order protects reused
  // textures and uniform offsets without waiting on a GPU fence in the UI.
  const transfers=createCompositionUploads(device.queue);
  const groups=new WeakMap();
  const views=new WeakMap();
  function view(texture) {
    if (!views.has(texture)) views.set(texture,texture.createView());
    return views.get(texture);
  }
  function bindings(src,mask,noise) {
    const simple=src===mask && src===noise;
    if (simple && groups.has(src)) return groups.get(src);
    const group=device.createBindGroup({layout,entries:[
      {binding:0,resource:{buffer:uniforms,size:240}},
      {binding:1,resource:sampler},
      ...[src,mask,noise].map((texture,i)=>({binding:i+2,resource:view(texture)})),
    ]});
    if (simple) groups.set(src,group);
    return group;
  }
  let free=new Map();
  function render(target,plan,baseRevision) {
    const {width,height}=target.canvas;
    if (canvas.width!==width) canvas.width=width;
    if (canvas.height!==height) canvas.height=height;
    const next=new Map();
    const wanted=new Set();
    for (const {source,fx,revision} of plan) {
      if (source.bgra || source.coverage) wanted.add(source);
      if (revision) wanted.add(revision);
      if (fx) wanted.add(fx.noise);
    }
    // Mutable base canvases can resize. Their revision is only valid for
    // the current dimensions and is handled by the normal pool.
    const matches=transfers.reserve(free,wanted);
    function acquire(w,h,type=format,identity) {
      const key=type+':'+w+'x'+h;
      const texture=matches.get(identity) ?? free.get(key)?.pop() ?? device.createTexture({
        size:[w,h],format:type,usage:usage|GPUTextureUsage.COPY_DST,
      });
      if (identity) matches.delete(identity);
      if (!next.has(key)) next.set(key,[]);
      next.get(key).push(texture);
      return texture;
    }
    const uploaded=new Map();
    function upload(source,revision) {
      if (source.gpuTexture) return source.gpuTexture;
      if (uploaded.has(source)) return uploaded.get(source);
      const {bgra,coverage}=source;
      const w=coverage ? source.sw : source.width,h=coverage ? source.sh : source.height;
      const texture=acquire(w,h,coverage?'r8unorm':bgra?'bgra8unorm':format,revision??source);
      transfers.upload(texture,source,source===plan[0].source ? baseRevision : revision);
      uploaded.set(source,texture);
      return texture;
    }

    const output=context.getCurrentTexture();
    const encoder=device.createCommandEncoder();
    let pass,current,pipeline,count=0,effects=0;
    function draw(name,dst,src,rect,{alpha=1,data,fx,opaque=false,mask=src,noise=src,scissor,edge}={}) {
      if (current!==dst) {
        pass?.end();
        pass=encoder.beginRenderPass({colorAttachments:[{
          view:view(dst),storeOp:'store',loadOp:count && dst===output?'load':'clear',
          clearValue:[0,0,0,0],
        }]});
        current=dst;
        pipeline=null;
      }
      const offset=count++*stride;
      const start=offset/4;
      params.set([...rect,dst.width,dst.height,alpha,fx?.alpha??Number(opaque)],start);
      params.fill(0,start+24,start+60);
      if (edge) params.set(edge,start+24);
      if (data) params.set(data,start+8);
      if (fx) {
        params.set(fx.color,start+12);
        params.set(fx.light,start+16);
        params.set(fx.background,start+20);
      }
      const group=bindings(src,mask,noise);
      if (pipeline!==name) {
        pass.setPipeline(pipelines[name]);
        pipeline=name;
      }
      pass.setBindGroup(0,group,[offset]);
      pass.setScissorRect(...(scissor ?? full(dst.width,dst.height)));
      pass.draw(4);
    }
    for (const {source,rect,alpha,clip,fx,revision,edge} of plan) {
      const image=upload(source,revision);
      if (!fx) {
        if (source.coverage) draw('coverage',output,image,rect,
          {alpha,scissor:clip,edge,data:[...source.insets,...source.color]});
        else draw('image',output,image,rect,{alpha,scissor:clip,edge,opaque:!!(source.bgra || source.gpuTexture) && source.opaque});
        continue;
      }
      effects++;
      const [,,w,h]=rect;
      const scale=fx.sigma>=12?4:fx.sigma>=6?2:1;
      const sw=Math.ceil(w/scale),sh=Math.ceil(h/scale);
      const a=acquire(sw,sh),b=acquire(sw,sh),area=full(sw,sh);
      transfers.overwrite(a);
      transfers.overwrite(b);
      draw('reduce',a,output,area,{data:rect,fx});
      draw('gaussian',b,a,area,{data:[1,0,fx.sigma*sw/w,0]});
      draw('gaussian',a,b,area,{data:[0,1,fx.sigma*sh/h,0]});
      draw('acrylic',output,a,rect,{alpha,fx,mask:image,noise:upload(fx.noise),scissor:clip,edge});
    }
    pass.end();
    device.queue.writeBuffer(uniforms,0,params.buffer,0,count*stride);
    device.queue.submit([encoder.finish({label:effects?'Execute acrylic':plan.some(item=>item.source.gpuTexture)?'Execute DXGI composition':'Execute composition'})]);
    target.save();
    target.globalCompositeOperation='copy';
    target.drawImage(canvas,0,0);
    target.restore();
    for (const textures of free.values()) for (const texture of textures) texture.destroy();
    // Preserve slot order when the next frame draws the same sprites.
    for (const textures of next.values()) textures.reverse();
    free=next;
  }
  return render;
}

// Preflight the entire target before submitting any GPU work. A Canvas
// fallback must see the original base and all layers in painter order.
export function planComposition(base,layers,resolve,backplate,limit) {
  const {width,height}=base;
  if (width>limit || height>limit) return null;
  const clips=[full(width,height)],edges=[undefined];
  const nearInteger=x=>Math.abs(Math.round(x)-x)<1e-5;
  const plan=[{source:base,rect:clips[0],alpha:1}];
  let pixels=width*height,draws=1,background;
  for (const layer of layers) {
    const clip=clips.at(-1);
    let edge=edges.at(-1);
    if (layer.clip) {
      if (!layer.axis || layer.rounded || !layer.quad ||
          !layer.quad.flat().every(nearInteger)) return null;
      const [[x,y],,[u,v]]=layer.quad.map(point=>point.map(Math.round));
      const radii=layer.softShape?.bounds?.radii;
      if (radii && radii.some(([rx,ry])=>rx>0 && ry>0)) {
        const [a,b,c,d]=layer.softShape.matrix;
        if (b || c || a<=0 || d<=0) return null;
        if (edge?.length===36) return null;
        edge=[...(edge??[]),x,y,u,v,...radii.map(r=>r[0]*a),...radii.map(r=>r[1]*d)];
      }
      edges.push(edge);
      const l=Math.max(clip[0],Math.min(x,u)),t=Math.max(clip[1],Math.min(y,v));
      const r=Math.min(clip[0]+clip[2],Math.max(x,u)),b=Math.min(clip[1]+clip[3],Math.max(y,v));
      clips.push([l,t,Math.max(0,r-l),Math.max(0,b-t)]);
      continue;
    }
    if (layer.endClip) {
      if (clips.length===1) return null;
      clips.pop();
      edges.pop();
      continue;
    }
    if (!layer.matrix) return null;
    const [a,b,c,d,tx,ty]=layer.matrix;
    const x=Math.round(tx),y=Math.round(ty);
    if (b || c || !(a>0 && d>0) || !nearInteger(tx) || !nearInteger(ty)) return null;
    // A DirectComposition swap chain can be scaled to its visible content
    // rectangle, e.g. to crop an even-sized video surface to an odd width.
    // The image shader samples a normalized UV with a linear clamp.
    const scaledSnapshot=layer.snapshot && layer.smoothing && !layer.soft;
    if ((a!==1 || d!==1) && !layer.raster?.path && !scaledSnapshot) return null;
    if (!clip[2] || !clip[3] || !layer.alpha) continue;
    // The image shader can ignore BGRX padding directly. Acrylic needs an
    // actual alpha mask, so keep the converted opaque input for that case.
    const direct=layer.raster?.bgra && !(layer.raster.opaque && layer.raster.effect);
    const source=layer.raster?.coverage || direct ? layer.raster : resolve(layer);
    if (!source) continue;
    // The matrix is made of float32 coefficients. Only snap if the
    // resulting size is integral at shader precision.
    const aligned=n=>nearInteger(n) || (scaledSnapshot && Math.fround(n)===Math.round(n));
    if (!aligned(source.width*a) || !aligned(source.height*d)) return null;
    const w=Math.round(source.width*a),h=Math.round(source.height*d);
    if (x+w<=clip[0] || y+h<=clip[1] || x>=clip[0]+clip[2] || y>=clip[1]+clip[3]) continue;
    if (w>limit || h>limit) return null;
    let fx;
    if (layer.raster?.effect) {
      fx=acrylicPlan(layer.raster.effect);
      if (!fx || x<0 || y<0 || x+w>width || y+h>height) return null;
      background??=backplate();
      if (!background) return null;
      fx.background=background;
      pixels+=2*w*h+fx.noise.width*fx.noise.height;
      draws+=3;
    }
    pixels+=w*h;
    if (++draws>maxDraws || pixels>maxPixels) return null;
    const revision=layer.raster?.path ? layer.raster : undefined;
    plan.push({source,rect:[x,y,w,h],alpha:layer.alpha,clip,fx,revision,edge});
  }
  return clips.length===1 && pixels<=maxPixels ? plan : null;
}

function backplate(canvas) {
  const value=getComputedStyle(canvas).getPropertyValue('--dwm-client-backplate').trim();
  if (!value) return [0,0,0,0];
  if (!/^#[0-9a-f]{6}$/i.test(value)) return null;
  return [...value.slice(1).match(/../g).map(hex=>parseInt(hex,16)/255),1];
}

function createPresenter(invalidate,gpu,sharedDevice) {
  let started=false,retired=false,device,render;
  function retire(error) {
    if (retired) return;
    retired=true;
    render=null;
    if (!sharedDevice) device?.destroy();
    if (error) {
      console.warn('Execute composition switched to Canvas',error.message);
      invalidate();
    }
  }
  async function start() {
    started=true;
    if (sharedDevice) device=sharedDevice;
    else {
      const adapter=await gpu.requestAdapter();
      if (!adapter || retired) return;
      device=await adapter.requestDevice();
      if (retired) { device.destroy(); return; }
    }
    device.lost.then(retire);
    device.addEventListener('uncapturederror',event=>retire(event.error));
    const ready=await createRenderer(device);
    if (!retired) {
      render=ready;
      invalidate();
    }
  }
  return {
    ready() {
      if (!started && (gpu || sharedDevice) && !retired) start().catch(retire);
      return render ? device.limits.maxTextureDimension2D : 0;
    },
    draw(target,plan,baseRevision) {
      try {
        render(target,plan,baseRevision);
        return true;
      } catch (error) {
        retire(error);
        return false;
      }
    },
    dispose:()=>retire(),
  };
}

// Backdrop effects allocate transient targets. Keep loss of that presenter
// independent of ongoing D3D11 updates. A snapshot's transferable bitmap is
// the same revision as its texture, and can be used on the other device.
export function prepareEffectPresentation(plan,limit) {
  for (const item of plan) {
    if (item.source.gpuTexture) {
      if (!item.source.bitmap) return false;
      item.source=item.source.bitmap;
    }
    if (item.source.width>limit || item.source.height>limit) return false;
  }
  return true;
}

export function createCompositionGpu(invalidate,gpu=globalThis.navigator?.gpu,sharedDevice) {
  const primary=createPresenter(invalidate,gpu,sharedDevice);
  const effects=sharedDevice && createPresenter(invalidate,gpu);
  return {
    paint(target,base,layers,resolve,baseRevision) {
      const limit=primary.ready();
      if (!limit) return false;
      const plan=planComposition(base,layers,resolve,()=>backplate(target.canvas),limit);
      if (!plan) return false;
      if (effects && plan.some(item=>item.fx)) {
        const max=effects.ready();
        if (!max || !prepareEffectPresentation(plan,max)) return false;
        return effects.draw(target,plan,baseRevision);
      }
      return primary.draw(target,plan,baseRevision);
    },
    dispose() {
      effects?.dispose();
      primary.dispose();
    },
  };
}
