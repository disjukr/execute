import {bcFamily,textureRows,validVolume,validVolumeFormat,validBlockBox,validVolumeUpload,volumeLevel,volumeCopy,volumeTargetFormat,validVolumeTarget,validMipRange,validD3D11Count,validD3D11Viewport} from "./contract.js";

// Shared DXGI resource table for the WebGPU runtime and isolated SDK tests.
// A draw can reference only resources owned by this device.
const invalid=0xc000000d, removed=0xc0000008, noMemory=0xc0000017;
const allocateDepth=27,clearDepth=28,drawGeometry=29,drawIndexed=30,drawInline=31,allocateVolume=32,uploadVolume=33,copyVolume=34,generateMips=35;
const topologies=["triangle-list","triangle-strip","line-list","line-strip","point-list"];
const blendFactors=[null,"zero","one","src","one-minus-src","src-alpha","one-minus-src-alpha",
  "dst-alpha","one-minus-dst-alpha","dst","one-minus-dst","src-alpha-saturated",
  null,null,null,null,"src1","one-minus-src1","src1-alpha","one-minus-src1-alpha"];
const blendOps=[null,"add","subtract","reverse-subtract","min","max"];
function blendComponent(word) {
  const srcFactor=blendFactors[word&255],dstFactor=blendFactors[(word>>>8)&255],operation=blendOps[word>>>16];
  if (!srcFactor || !dstFactor || !operation) return;
  // MIN and MAX ignore the D3D factors. WebGPU requires both to be ONE.
  return operation==="min" || operation==="max" ? {operation,srcFactor:"one",dstFactor:"one"} :
    {operation,srcFactor,dstFactor};
}
const depthCompare=[null,'never','less','equal','less-equal','greater','not-equal','greater-equal','always'];
const open=1, allocate=2, upload=3, destroy=4, present=5, close=6, freeze=7, dropSnapshot=8, allocateTarget=9, clearTarget=10, deviceStatus=11, allocateVertexBuffer=12, createStage=13, createLayout=14, validateBound=15, drawTriangle=16, copyResource=17, copyRegion=18, allocateReadback=19, readbackTexture=20, waitForSubmissions=24, uploadRegion=25, drawTexture=26;

const stencilOps=[null,'keep','zero','replace','increment-clamp','decrement-clamp','invert','increment-wrap','decrement-wrap'];
function stencilFace(word) {
  const failOp=stencilOps[word&255], depthFailOp=stencilOps[word>>>8&255];
  const passOp=stencilOps[word>>>16&255], compare=depthCompare[word>>>24];
  return failOp && depthFailOp && passOp && compare && {failOp,depthFailOp,passOp,compare};
}

// A decoded RGBA texture cannot reproduce the original BC endpoints and
// indices during a staging read. Keep blocks only on the decoder path.
function volumeBlocks(surface,{mipLevel,x=0,y=0,z=0}) {
  const {width,height,bytes}=volumeLevel(surface,mipLevel);
  const {block,rowBytes,rows}=textureRows(surface.format,width,height);
  const bytesPerSlice=rowBytes*rows;
  const data=surface.blocks[mipLevel] ??= new Uint8Array(bytes);
  const offset=z*bytesPerSlice+(y/4)*rowBytes+(x/4)*block;
  return {bytes:data.subarray(offset),bytesPerRow:rowBytes,bytesPerSlice};
}

function copyBlocks(format,{width,height,depth},src,dst) {
  const {rowBytes,rows}=textureRows(format,width,height);
  for (let z=0;z<depth;z++) for (let y=0;y<rows;y++) {
    const start=z*src.bytesPerSlice+y*src.bytesPerRow;
    dst.bytes.set(src.bytes.subarray(start,start+rowBytes),z*dst.bytesPerSlice+y*dst.bytesPerRow);
  }
}

export function bindDxgiTestDevice(device, {didPresent, publishSnapshot, snapshots, didCreateVertexBuffer,shaderService,readbackFixture=false,windowFixture=false,sampledTextures=false,statusWord,decodeBlocks,subscribeLoss}={}) {
  if (device.backend!=="webgpu" || !device.textureFormats.includes("bgra8unorm") ||
      !(publishSnapshot || snapshots || windowFixture ? device.textureSnapshots : device.presentTextureFormat==="bgra8unorm")) {
    throw Error("DXGI texture fixture requires a BGRA8 WebGPU canvas-backed device");
  }
  if (typeof device.lost?.then!=="function") throw Error("DXGI fixture requires owning-device loss notification");
  const resources=new Map();
  const textureEdge=Math.min(device.maxTextureDimension2D ?? 16384,16384);
  const textureLayers=Math.min(device.maxTextureArrayLayers ?? 256,2048);
  if (didCreateVertexBuffer && !device.immutableVertexBuffers)
    throw Error("Vertex-buffer callback requires the immutable GPU fixture");
  let attached=false,nextResource=0,tail=Promise.resolve();
  // Subscribe to this exact Worker device token's once-only loss, not a
  // mutable "current GPU" field. Reopening another device never heals it.
  let owningDeviceLost=false;
  // State-only D3D11 calls poll this device on the guest thread. Publish
  // lifecycle changes once so those calls need no broker or GPU round trip.
  function publishStatus(value) {
    if (statusWord) Atomics.store(statusWord,0,value);
  }
  const queries=new Map();
  function markLost() {
    owningDeviceLost=true;
    queries.clear();
    publishStatus(removed);
  }
  publishStatus(removed);
  const unsubscribe=subscribeLoss?.(markLost);
  if (!subscribeLoss) Promise.resolve(device.lost).then(markLost,markLost);
  async function retire(resource) {
    if (!resource.guest && !resource.consumers) {
      resource.destroyed ??= resource.depth ? resource.depth.destroy() :
        resource.shader ? shaderService.release(resource.shader) :
        resource.indexBuffer ? device.destroyIndexBuffer(resource.indexBuffer) :
        resource.vertexBuffer ? device.destroyVertexBuffer(resource.vertexBuffer) :
        device.destroyTexture(resource.texture);
      await resource.destroyed;
    }
  }
  function boundShaders(data) {
    return ["vertex","pixel","layout"].map((kind,i)=>{
      const record=resources.get(data.getUint32(i*4,true));
      return record?.shader?.kind===kind ? record.shader : undefined;
    });
  }
  function decodedFormat(format) {
    return format.endsWith("-srgb") ? "rgba8unorm-srgb" : "rgba8unorm";
  }

  async function dispatch({command,resource,width,height,bytesPerRow,bytes,layout,length,publishDxgiWindow,format="bgra8unorm",
      mipLevelCount=1,arrayLayerCount=1,subresource=0,volume,sampleCount=1,video}) {
    if (sampleCount!==1 && (sampleCount!==4 || (command!==allocateTarget && command!==allocateDepth))) return invalid;
    if (command===open) {
      if (owningDeviceLost) return removed;
      if (attached) return invalid;
      attached=true;
      publishStatus(0);
      return 0;
    }
    if (command===dropSnapshot) return snapshots?.drop(resource) ? 0 : removed;
    if (!attached) return removed;
    if (command===waitForSubmissions) {
      if (owningDeviceLost || !device.waitForSubmissions) return removed;
      try { await device.waitForSubmissions(); } catch { return removed; }
      return owningDeviceLost ? removed : 0;
    }
    if (command===deviceStatus) return owningDeviceLost ? removed : 0;
    if (command===36) {
      if (owningDeviceLost || !device.measureGpu) return removed;
      if (![0,2,3].includes(width) || !Number.isInteger(resource) || resource<=0 || resource>0xffffffff)
        return invalid;
      if (height===1) {
        // Reissuing a query supersedes any pending result. Its old promise
        // can complete without mutating the replacement or reusing its ID.
        const entry={kind:width,result:1};
        queries.set(resource,entry);
        Promise.resolve(device.measureGpu(width)).then(value=>{
          entry.result=new Uint32Array([Number(value&0xffffffffn),Number(value>>32n)]);
        }).catch(()=>{entry.result=removed;});
        return 0;
      }
      const entry=queries.get(resource);
      if (entry?.kind!==width) return invalid;
      if (height===2) return entry.result;
      if (height!==3) return invalid;
      queries.delete(resource);
      return 0;
    }
    if (command===close) {
      if (resources.size) return invalid;
      queries.clear();
      attached=false;
      publishStatus(removed);
      return 0;
    }
    if ((command===allocateReadback || command===readbackTexture) && !readbackFixture) return 0xc00000bb;
    if (command===allocate || command===allocateTarget || command===allocateReadback) {
      const renderTarget=command===allocateTarget;
      const readback=command===allocateReadback;
      if (renderTarget && (!device.textureClears ||
          !(device.renderTargetFormats ?? ["bgra8unorm"]).includes(format))) return invalid;
      const bc=bcFamily(format);
      const decode=bc && !device.textureFormats?.includes(format);
      if (bc) {
        if (!sampledTextures || command!==allocate || ((width|height)&3) || (decode && !decodeBlocks)) return invalid;
      } else if (format==="rgba8unorm-srgb" || format==="bgra8unorm-srgb" || format==="r8unorm" || format==="rg8unorm") {
        if (!sampledTextures || command!==allocate) return invalid;
      } else if (format!=="bgra8unorm" && (format!=="rgba8unorm" || (!renderTarget && !readback && !sampledTextures))) return invalid;
      const maxEdge=renderTarget || sampledTextures ? textureEdge : 128;
      if (!Number.isInteger(width) || !Number.isInteger(height) ||
          width<=0 || height<=0 || width>maxEdge || height>maxEdge) return invalid;
      if (nextResource===0x7fffffff) return noMemory;
      const chain=mipLevelCount!==1 || arrayLayerCount!==1;
      if (chain && (!sampledTextures || command!==allocate || !Number.isInteger(mipLevelCount) ||
          mipLevelCount<1 || mipLevelCount>32-Math.clz32(Math.max(width,height)) ||
          !Number.isInteger(arrayLayerCount) || arrayLayerCount<1 || arrayLayerCount>textureLayers)) return invalid;
      const texture=await device.createTexture2D({width,height,format:decode ? decodedFormat(format) : format,
        ...(sampleCount>1 ? {sampleCount} : {}),
        ...(chain ? {mipLevelCount,arrayLayerCount} : {}),
        ...(renderTarget ? {renderTarget:true} : {})});
      resources.set(++nextResource,{texture,width,height,format,bc,decode,renderTarget,readback,mipLevelCount,arrayLayerCount,sampleCount,
        producer:0,guest:true,consumers:0});
      return nextResource;
    }
    if (command===allocateVolume) {
      if (!sampledTextures || !device.createTexture3D || !device.uploadTexture3D || resource ||
          !validVolume(width,height,volume?.depth,volume?.mipLevelCount,volume?.format) ||
          !validVolumeFormat(volume.format,width,height)) return invalid;
      if (nextResource===0x7fffffff) return noMemory;
      const {depth,mipLevelCount,format,renderTarget,autoMips}=volume;
      if (autoMips!==undefined && (autoMips!==true || !renderTarget || !device.generateVolumeMips)) return invalid;
      const native=device.volumeTextureFormats?.includes(format);
      if (renderTarget!==undefined && (renderTarget!==true || !native || !device.clearTexture3D ||
          !volumeTargetFormat(format))) return invalid;
      const expand=!native && (format==="a8unorm" || format==="r8unorm");
      const bc=bcFamily(format);
      const blocks=bc && !native ? [] : undefined;
      if (blocks && !decodeBlocks) return invalid;
      const texture=await device.createTexture3D({width,height,depth,mipLevelCount,
        format:expand || blocks ? decodedFormat(format) : format,...(renderTarget ? {renderTarget} : {})});
      resources.set(++nextResource,{texture,width,height,volumeDepth:depth,mipLevelCount,format,expand,bc,blocks,renderTarget,autoMips,
        producer:0,guest:true,consumers:0});
      return nextResource;
    }
    if (command===allocateDepth) {
      if (owningDeviceLost) return removed;
      if (!device.createDepth || !Number.isInteger(width) || !Number.isInteger(height) ||
          width<1 || width>textureEdge || height<1 || height>textureEdge) return invalid;
      if (nextResource===0x7fffffff) return noMemory;
      if (format!=="bgra8unorm" && format!=="depth32float" && format!=="depth32float-stencil8") return invalid;
      const depthFormat=format==="bgra8unorm" ? "depth24plus-stencil8" : format;
      const depth=device.createDepth(width,height,depthFormat,sampleCount);
      resources.set(++nextResource,{depth,depthFormat,width,height,sampleCount,guest:true,consumers:0});
      return nextResource;
    }
    if (command===allocateVertexBuffer && width) {
      if (owningDeviceLost) return removed;
      if (!device.createGeometryBuffer || (width!==1 && width!==2) || height || bytesPerRow ||
          !(bytes instanceof Uint8Array) || !bytes.byteLength || bytes.byteLength>4194304 ||
          bytes.byteLength%(width===2 ? 2 : 4)) return invalid;
      if (nextResource===0x7fffffff) return noMemory;
      const buffer=await device.createGeometryBuffer(bytes,width===2);
      resources.set(++nextResource,{[width===2?"indexBuffer":"vertexBuffer"]:buffer,guest:true,consumers:0});
      return nextResource;
    }
    if (command===allocateVertexBuffer) {
      if (!device.immutableVertexBuffers || !didCreateVertexBuffer || !(bytes instanceof Uint8Array) ||
          !bytes.byteLength || bytes.byteLength%4 || bytes.byteLength>65536) return invalid;
      if (nextResource===0x7fffffff) return noMemory;
      const vertexBuffer=await device.createImmutableVertexBuffer(bytes);
      try { didCreateVertexBuffer(vertexBuffer); }
      catch (error) { await device.destroyVertexBuffer(vertexBuffer); throw error; }
      resources.set(++nextResource,{vertexBuffer,guest:true,consumers:0});
      return nextResource;
    }
    if (command===createStage || command===createLayout) {
      if (!shaderService) return 0xc00000bb;
      if (owningDeviceLost) return removed;
      if (!(bytes instanceof Uint8Array) || !bytes.byteLength ||
          (height!==0 && height!==1)) return invalid;
      const persistent=height===1;
      if (persistent && nextResource===0x7fffffff) return noMemory;
      const kind=command===createLayout ? "layout" : width===1 ? "vertex" : width===2 ? "pixel" : "";
      if (!kind) return invalid;
      const shader=await shaderService.create({bytes,kind,layout,persistent});
      if (!persistent) return 0;
      if (!shader || shader.kind!==kind) return invalid;
      resources.set(++nextResource,{shader,guest:true,consumers:0});
      return nextResource;
    }
    if (command===validateBound) {
      if (!shaderService?.validateBound) return 0xc00000bb;
      if (owningDeviceLost) return removed;
      if (!(bytes instanceof Uint8Array) || bytes.byteLength!==12) return invalid;
      const data=new DataView(bytes.buffer,bytes.byteOffset,12);
      const bound=boundShaders(data);
      if (bound.some(handle=>!handle)) return invalid;
      return await shaderService.validateBound(...bound) ? 0 : invalid;
    }
    const surface=resources.get(resource);
    if (!surface) return removed;
    if (command===destroy) {
      resources.delete(resource);
      surface.guest=false;
      await retire(surface);
      return 0;
    }
    if (command===uploadVolume) {
      if (!(bytes instanceof Uint8Array) ||
          !validVolumeUpload(surface,volume,width,height,bytesPerRow,bytes.byteLength)) return invalid;
      const {x,y,z,depth,mipLevel}=volume;
      let {bytesPerSlice}=volume;
      const region={x,y,z,width,height,depth,mipLevel};
      let original;
      if (surface.blocks) {
        original={bytes,bytesPerRow,bytesPerSlice};
        const {rowBytes,rows}=textureRows(surface.format,width,height);
        const sliceSpan=(rows-1)*bytesPerRow+rowBytes;
        // The Wine decoder lends us a view until the next call.
        const data=new Uint8Array(width*height*depth*4);
        for (let slice=0;slice<depth;slice++) {
          const start=slice*bytesPerSlice;
          const rgba=await decodeBlocks(surface.bc,{width,height,bytesPerRow,
            bytes:bytes.subarray(start,start+sliceSpan)});
          data.set(rgba,slice*width*height*4);
        }
        bytes=data;
        bytesPerRow=width*4;
        bytesPerSlice=bytesPerRow*height;
      } else if (surface.expand) {
        // A backend without single-channel views still receives only the
        // updated box, with D3D's default values in the other channels.
        const data=new Uint8Array(width*height*depth*4),alpha=surface.format==="a8unorm";
        for (let slice=0,p=0;slice<depth;slice++) for (let row=0;row<height;row++) {
          const offset=slice*bytesPerSlice+row*bytesPerRow;
          for (let col=0;col<width;col++,p+=4) {
            if (!alpha) data[p]=bytes[offset+col];
            data[p+3]=alpha ? bytes[offset+col] : 255;
          }
        }
        bytes=data;
        bytesPerRow=width*4;
        bytesPerSlice=bytesPerRow*height;
      }
      surface.producer=await device.uploadTexture3D(surface.texture,region,{data:bytes,bytesPerRow,bytesPerSlice});
      if (original) copyBlocks(surface.format,region,original,volumeBlocks(surface,region));
      return 0;
    }
    if (command===generateMips) {
      if (owningDeviceLost) return removed;
      if (!surface.autoMips || !validMipRange(surface.mipLevelCount,volume) ||
          width || height || bytesPerRow!==undefined || bytes!==undefined) return invalid;
      const serial=await device.generateVolumeMips(surface.texture,volume);
      if (owningDeviceLost || !Number.isSafeInteger(serial) || serial<=surface.producer) return removed;
      surface.producer=serial;
      return 0;
    }
    if (command===copyVolume) {
      if (owningDeviceLost) return removed;
      const source=resources.get(width);
      const regions=volumeCopy(source,surface,bytes);
      if (!regions || height!==0 || bytesPerRow!==undefined || volume!==undefined) return invalid;
      const serial=await device.copyTexture3D(source.texture,surface.texture,...regions);
      if (owningDeviceLost) return removed;
      if (!Number.isSafeInteger(serial) || serial<=Math.max(source.producer,surface.producer))
        throw Error("D3D11 volume copy did not produce a new submission");
      if (surface.blocks) copyBlocks(surface.format,regions[0],
        volumeBlocks(source,regions[0]),volumeBlocks(surface,regions[1]));
      surface.producer=serial;
      return 0;
    }
    if (command===readbackTexture && volume!==undefined) {
      if (owningDeviceLost) return removed;
      const size=volumeLevel(surface,volume?.mipLevel);
      if (!size || size.bytes!==length) return invalid;
      if (surface.blocks) return volumeBlocks(surface,{mipLevel:volume.mipLevel}).bytes.slice();
      const {width,height,depth}=size;
      const pixels=await device.readTexture3D(surface.texture,{x:0,y:0,z:0,width,height,depth,mipLevel:volume.mipLevel});
      if (owningDeviceLost) return removed;
      if (!(pixels instanceof Uint8Array) || pixels.byteLength!==(surface.expand ? length*4 : length))
        throw Error("Invalid volume staging readback length");
      if (length===pixels.byteLength) return pixels;
      const data=new Uint8Array(length);
      for (let i=0,p=surface.format==="a8unorm" ? 3 : 0;i<length;i++,p+=4) data[i]=pixels[p];
      return data;
    }
    let targetWidth=surface.width,targetHeight=surface.height;
    if (surface.volumeDepth) {
      if (!surface.renderTarget || ![clearTarget,drawGeometry,drawIndexed,drawInline].includes(command) ||
          !validVolumeTarget(surface.volumeDepth,surface.mipLevelCount,volume)) return invalid;
      ({width:targetWidth,height:targetHeight}=volumeLevel(surface,volume.mipLevel));
    } else if (volume!==undefined) return invalid;
    if (command==="videoBlt") {
      if (owningDeviceLost) return removed;
      if (!surface.renderTarget || surface.sampleCount!==1 || surface.format!=="bgra8unorm" ||
          !device.videoBlt || !video?.frame) return invalid;
      surface.producer=await device.videoBlt(surface.texture,video);
      return 0;
    }
    if (command===clearDepth) {
      if (owningDeviceLost) return removed;
      const fp=surface.depthFormat==="depth32float",withStencil=surface.depthFormat==="depth32float-stencil8";
      if (!surface.depth || !device.clearDepth || !Number.isInteger(width) || width<1 || width>0xff03 ||
          format!==(fp || withStencil ? surface.depthFormat : "bgra8unorm") || !Number.isInteger(height) || height<0 ||
          (fp ? width!==1 || height>0x3f800000 : (width&~0xff03) || !(width&3) || height>(withStencil ? 0x3f800000 : 0xffffff))) return invalid;
      const z=fp || withStencil ? new Float32Array(Uint32Array.of(height).buffer)[0] : height/0xffffff;
      device.clearDepth(surface.depth,width&3,z,width>>>8);
      return 0;
    }
    if (surface.vertexBuffer || surface.indexBuffer || surface.shader || surface.depth) return invalid;
    if (surface.bc && command!==upload && command!==uploadRegion) return invalid;
    const rect={x:0,y:0,width:surface.width,height:surface.height};
    if (command===readbackTexture) {
      if (owningDeviceLost) return removed;
      if (!surface.readback || !surface.producer || length!==surface.width*surface.height*4) return invalid;
      const result=await device.readTexture2D(surface.texture,rect);
      if (owningDeviceLost) return removed;
      if (!(result instanceof Uint8Array) || result.byteLength!==length)
        throw Error("Invalid BGRA staging readback length");
      return result;
    }
    if (surface.readback && command!==copyResource && command!==copyRegion) return invalid;
    const windowPresent=command===present && windowFixture && surface.renderTarget && typeof publishDxgiWindow==="function";
    if (((command===present && !windowPresent) || command===drawTriangle) && surface.format!=="bgra8unorm") return invalid;
    if (((command===upload && (!sampledTextures || surface.renderTarget)) || (command===present && !windowPresent)) &&
        (surface.width>128 || surface.height>128)) return invalid;
    if (command===freeze) {
      if (!snapshots || !surface.producer || (width!==0 && width!==1) || height) return invalid;
      return await snapshots.freeze(surface.texture,surface.producer,width ? "opaque" : undefined) || removed;
    }
    if (command===drawGeometry || command===drawIndexed || command===drawInline) {
      const inline=command===drawInline;
      let header=command===drawGeometry ? 48 : 96;
      if (owningDeviceLost) return removed;
      if (!device.drawGeometry || !surface.renderTarget || !(bytes instanceof Uint8Array) ||
          bytes.byteLength<header || bytes.byteOffset%4 || bytes.byteLength%16) return invalid;
      const bound=boundShaders(new DataView(bytes.buffer,bytes.byteOffset,12));
      const [,,layoutId,vb,offset,first,count,stride,depthId,state,vsSize,psSize]=new Uint32Array(bytes.buffer,bytes.byteOffset,12);
      const inlineVertices=!!(state&(1<<28));
      if (inlineVertices && (command!==drawGeometry || !sampledTextures || !vb || vb%4 || vb>65536)) return invalid;
      const generated=command===drawGeometry && !layoutId && !vb && !offset && !stride &&
        bound[0]?.inputs?.every(input=>input.system===6 || input.system===8);
      if (generated) bound[2]={kind:'layout',generated:true,signature:JSON.stringify(bound[0].inputs)};
      if (bound.some(handle=>!handle)) return invalid;
      const buffer=inline || inlineVertices ? undefined : resources.get(vb), depth=resources.get(depthId);
      const compare=state&15, cull=(state>>>5)&3;
      const streams=[];
      const extraStreams=state>>>8&15, pairs=state>>>12&31, stencil=state>>>17&1, hasViewport=state>>>18&1;
      const topology=topologies[state>>>19&7],output=state>>>22&1,sampleMask=state>>>23&15,instanced=state>>>27&1;
      if ((output && command!==drawGeometry) || state>>>29 ||
          !!sampleMask!==(surface.sampleCount===4)) return invalid;
      header+=output*32;
      if (!topology || !validD3D11Count(count,topology) || pairs>16 ||
          header+(extraStreams+pairs+stencil+2*hasViewport+instanced)*16>bytes.byteLength) return invalid;
      for (let j=0;j<extraStreams;j++,header+=16) {
        const [id,offset,stride,reserved]=new Uint32Array(bytes.buffer,bytes.byteOffset+header,4);
        const handle=inlineVertices ? undefined : resources.get(id)?.vertexBuffer;
        if ((inlineVertices ? id || !stride || offset>=vb : !handle) ||
            offset%4 || stride%4 || stride>2048 || reserved) return invalid;
        streams.push({handle,offset,stride});
      }
      const images=[], samplers=[];
      let mipRanges;
      if (pairs) {
        const {textureSlots=[],samplerSlots=[]}=bound[1];
        if (pairs!==Math.max(textureSlots.length,samplerSlots.length)) return invalid;
        for (let j=0;j<pairs;j++,header+=16) {
          const [binding,id,s,filter]=new Uint32Array(bytes.buffer,bytes.byteOffset+header,4);
          const t=binding===0xffffffff ? binding : binding&255;
          if (t!==(textureSlots[j] ?? 0xffffffff) || s!==(samplerSlots[j] ?? 0xffffffff)) return invalid;
          if (t!==0xffffffff) {
            const source=resources.get(id);
            if (id && (source===surface || !source?.texture || source.readback || !source.producer ||
                !!source.volumeDepth!==(bound[1].textureDimensions?.[j]==="3d"))) return invalid;
            if (binding!==t) {
              const baseMipLevel=binding>>>8&255,mipLevelCount=binding>>>16;
              if (!id || !source.volumeDepth || !mipLevelCount ||
                  baseMipLevel+mipLevelCount>source.mipLevelCount) return invalid;
              (mipRanges??=[])[j]={baseMipLevel,mipLevelCount};
            }
            images.push(id ? source.texture : null);
          } else if (id) return invalid;
          if (s!==0xffffffff) {
            const u=filter>>>8&15,v=filter>>>12&15;
            if ((filter&~0x3f3315) || !u || !v || ((filter>>>16&15) && (filter&0x15)!==0x15)) return invalid;
            samplers.push(filter);
          } else if (filter) return invalid;
        }
      }
      let faces,stencilReference;
      if (stencil) {
        const [front,back,masks,ref]=new Uint32Array(bytes.buffer,bytes.byteOffset+header,4);
        const stencilFront=stencilFace(front), stencilBack=stencilFace(back);
        if (!depth?.depth || depth.depthFormat==="depth32float" || !stencilFront || !stencilBack ||
            masks>0xffff || ref>255) return invalid;
        faces={stencilFront,stencilBack,stencilReadMask:masks&255,stencilWriteMask:masks>>>8};
        stencilReference=ref;
        header+=16;
      }
      let viewport;
      if (hasViewport) {
        viewport=Array.from(new Float32Array(bytes.buffer,bytes.byteOffset+header,6));
        const padding=new Uint32Array(bytes.buffer,bytes.byteOffset+header+24,2);
        if (!validD3D11Viewport(viewport) || padding[0] || padding[1]) return invalid;
        header+=32;
      }
      let instances;
      if (instanced) {
        const [count,first,pad0,pad1]=new Uint32Array(bytes.buffer,bytes.byteOffset+header,4);
        if (!count || pad0 || pad1) return invalid;
        instances={count,first};
        header+=16;
      }
      const payload=header+vsSize+psSize;
      if ((generated ? extraStreams : inlineVertices ? offset>=vb :
          inline ? !sampledTextures || extraStreams || first || offset || !vb || vb%4 :
          !buffer?.vertexBuffer) || !cull || compare>8 || !!compare!==!!depthId ||
          (depthId && (!depth?.depth || depth.width!==targetWidth || depth.height!==targetHeight ||
            depth.sampleCount!==(surface.sampleCount ?? 1))) ||
          vsSize>65536 || psSize>65536 || (vsSize|psSize)%16 ||
          (inline ? payload>=bytes.byteLength : payload+(inlineVertices ? Math.ceil(vb/16)*16 : 0)!==bytes.byteLength) ||
          (bound[0].uniformBytes ?? 0)>vsSize || (bound[1].uniformBytes ?? 0)>psSize ||
          (!generated && !stride) || stride>2048 || stride%4 || offset%4) return invalid;
      const options={format:surface.format,stride,topology,cullMode:[null,'none','front','back'][cull],
        ...(sampleMask ? {multisample:{count:surface.sampleCount,mask:sampleMask}} : {}),
        frontFace:state&128?'ccw':'cw',
        depthStencil:depthId ? {format:depth.depth.format ?? depth.depthFormat,depthWriteEnabled:!!(state&16),
          depthCompare:depthCompare[compare],...faces} : undefined};
      if (volume) options.volumeTarget=volume;
      if (stencil) options.stencilReference=stencilReference;
      if (viewport) options.viewport=viewport;
      if (streams.length) options.streams=streams;
      if (instances) options.instances=instances;
      if (command!==drawGeometry) {
        const draw=options.indexed={};
        const [ib,start,size,base,srv,filter]=new Uint32Array(bytes.buffer,bytes.byteOffset+48,6);
        const index=inline ? undefined : resources.get(ib),source=resources.get(srv);
        // Inline draws replace the two resource tokens with byte sizes and
        // append a single, 16-byte-padded vertex/index span after constants.
        if ((inline ? start || count*size!==ib || vb+ib>65536 ||
            payload+Math.ceil((vb+ib)/16)*16!==bytes.byteLength : !index?.indexBuffer) ||
            (size!==2 && size!==4) || start%size || filter>1 ||
            (srv && (source===surface || !source?.texture || source.readback || !source.producer))) return invalid;
        draw.index=inline ? {inline:true,width:size,offset:vb,base:base|0} :
          {handle:index.indexBuffer,width:size,offset:start,base:base|0};
        draw.sampled=source?.texture;
        draw.filter=filter ? "linear" : "nearest";
      }
      if (options.indexed || output) {
        const [left,top,right,bottom,colorWord,alphaWord,pad0,pad1]=new Uint32Array(
          bytes.buffer,bytes.byteOffset+(output ? 48 : 72),output ? 8 : 6);
        if (pad0 || pad1 || left>=right || right>targetWidth || top>=bottom || bottom>targetHeight ||
            colorWord>>>28 || alphaWord>>>24) return invalid;
        options.scissor={left,top,right,bottom};
        options.writeMask=colorWord>>>24;
        if ((colorWord&0xffffff) || alphaWord) {
          const color=blendComponent(colorWord&0xffffff),alpha=blendComponent(alphaWord);
          if (!color || !alpha) return invalid;
          options.blend={color,alpha};
        }
      }
      if (pairs) {
        options.images=images;
        if (mipRanges) options.mipRanges=mipRanges;
        options.samplers=samplers;
      } else if (bound[1].samplesTexture) {
        if (!options.indexed?.sampled || bound[1].textureSlots?.length>1 || bound[1].samplerSlots?.length>1 ||
            (options.indexed.sampled.type==="texture3d")!==(bound[1].textureDimensions?.[0]==="3d"))
          return invalid;
        options.images=[options.indexed.sampled];
        options.samplers=bound[1].samplerSlots?.length===0 ? [] :
          [options.indexed.filter==="linear" ? 0x3315 : 0x3300];
      }
      const constants=[bytes.subarray(header,header+vsSize),bytes.subarray(header+vsSize,payload)];
      const vertex=generated ? null : inline ? bytes.subarray(payload) :
        inlineVertices ? bytes.subarray(payload,payload+vb) : buffer.vertexBuffer;
      if (inlineVertices) {
        options.inlineVertices=true;
        for (const stream of streams) stream.handle=vertex;
      }
      const producer=await device.drawGeometry(surface.texture,vertex,offset,first,count,...bound,
        options,depth?.depth,constants);
      if (!Number.isSafeInteger(producer) || producer<=surface.producer) return removed;
      surface.producer=producer;
      return 0;
    }
    if (command===drawTriangle) {
      if (!shaderService || !device.drawFixtureTriangles) return 0xc00000bb;
      if (owningDeviceLost) return removed;
      if (!surface.renderTarget || !surface.producer || !(bytes instanceof Uint8Array) ||
          bytes.byteLength!==28) return invalid;
      const data=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
      const bound=boundShaders(data), buffer=resources.get(data.getUint32(12,true));
      if (bound.some(handle=>!handle) || !buffer?.vertexBuffer) return invalid;
      const producer=await device.drawFixtureTriangles(surface.texture,buffer.vertexBuffer,
        data.getUint32(16,true),data.getUint32(20,true),data.getUint32(24,true),...bound);
      if (!Number.isSafeInteger(producer) || producer<=surface.producer)
        throw Error("Triangle did not produce a newer renderer submission");
      surface.producer=producer;
      return 0;
    }
    if (command===copyResource || command===copyRegion) {
      if (owningDeviceLost) return removed;
      const source=resources.get(width);
      if (!(surface.renderTarget || surface.readback) || surface.sampleCount>1 ||
          !(source?.renderTarget || (command===copyResource && sampledTextures && source?.texture && !source.readback)) ||
          !source.producer || source===surface || source.format!==surface.format ||
          height!==0 || bytesPerRow!==undefined || layout!==undefined) return invalid;
      let region=rect,origin={x:0,y:0};
      if (command===copyRegion) {
        if (!(bytes instanceof Uint8Array) || bytes.byteLength!==24) return invalid;
        const words=new DataView(bytes.buffer,bytes.byteOffset,24);
        region={x:words.getUint32(0,true),y:words.getUint32(4,true),
          width:words.getUint32(8,true),height:words.getUint32(12,true)};
        origin={x:words.getUint32(16,true),y:words.getUint32(20,true)};
        if (!region.width || !region.height ||
            region.x>source.width-region.width || region.y>source.height-region.height ||
            origin.x>surface.width-region.width || origin.y>surface.height-region.height ||
            (!surface.producer && (region.width!==surface.width || region.height!==surface.height))) return invalid;
      } else if (source.width!==surface.width || source.height!==surface.height || bytes!==undefined) return invalid;
      const producer=await device.copyTexture2D(source.texture,surface.texture,region,origin);
      if (owningDeviceLost) return removed;
      if (!Number.isSafeInteger(producer) || producer<=Math.max(source.producer,surface.producer))
        throw Error("D3D11 copy did not produce a newer renderer submission");
      surface.producer=producer;
      return 0;
    }
    if (command===drawTexture) {
      const source=resources.get(width);
      if (owningDeviceLost) return removed;
      if (!device.paint2D || !surface.renderTarget || !source?.renderTarget || surface===source ||
          surface.format!=="bgra8unorm" || surface.format!==source.format ||
          !(bytes instanceof Uint8Array) || bytes.byteLength!==48 || height!==0 || bytesPerRow!==undefined)
        return invalid;
      surface.producer=await device.paint2D(surface.texture,bytes,true,source.texture);
      return 0;
    }
    if (command===22 || command===23) {
      if (!surface.renderTarget || surface.format!=="bgra8unorm" || !device.paint2D) return invalid;
      surface.producer=await device.paint2D(surface.texture,bytes,command===23);
      return 0;
    }
    if (command===clearTarget) {
      if (!surface.renderTarget || !(bytes instanceof Uint8Array) || bytes.byteLength!==16) return invalid;
      const input=new DataView(bytes.buffer,bytes.byteOffset,16);
      const rgba=Array.from({length:4},(_,i)=>input.getFloat32(i*4,true));
      surface.producer=volume ? await device.clearTexture3D(surface.texture,rgba,volume) :
        await device.clearTexture2D(surface.texture,rgba);
      return 0;
    }
    if (command===uploadRegion || command===upload) {
      const partial=command===uploadRegion;
      if (!(bytes instanceof Uint8Array) || !surface.texture || surface.readback) return invalid;
      let x=0,y=0;
      if (partial) {
        if ((!surface.renderTarget && !sampledTextures) || bytes.length<20 || bytes.length>65536+16) return invalid;
        const header=new DataView(bytes.buffer,bytes.byteOffset,16);
        [x,y,width,height]=[0,4,8,12].map(i=>header.getUint32(i,true));
        subresource=x>>>16;
        x&=65535;
        bytes=bytes.subarray(16);
      }
      const levels=surface.mipLevelCount;
      if (!Number.isInteger(subresource) || subresource<0 || subresource>=levels*surface.arrayLayerCount) return invalid;
      const mipLevel=subresource%levels,arrayLayer=Math.floor(subresource/levels);
      const w=Math.max(1,surface.width>>>mipLevel),h=Math.max(1,surface.height>>>mipLevel);
      if (!Number.isInteger(width) || !Number.isInteger(height) || width<=0 || height<=0 ||
          x+width>w || y+height>h || (!partial && (width!==w || height!==h))) return invalid;
      const {rowBytes,rows}=textureRows(surface.format,width,height);
      if (!validBlockBox(surface.format,x,y,width,height,w,h)) return invalid;
      if (partial) bytesPerRow=rowBytes;
      if (!Number.isInteger(bytesPerRow) || bytesPerRow<rowBytes || bytesPerRow>0xffffffff ||
          bytes.byteLength!==(rows-1)*bytesPerRow+rowBytes ||
          bytes.byteLength>(sampledTextures ? textureEdge*textureEdge*4 : 65536)) return invalid;
      if (surface.decode) {
        bytes=await decodeBlocks(surface.bc,{width,height,bytes,bytesPerRow});
        bytesPerRow=width*4;
      }
      const region={x,y,width,height,...(subresource ? {mipLevel,arrayLayer} : {})};
      surface.producer=await device.uploadTexture2D(surface.texture,region,{data:bytes,bytesPerRow});
      return 0;
    }
    if (command===present) {
      if (!surface.producer) return invalid;
      if (publishDxgiWindow!==undefined) {
        if (!windowFixture || !surface.renderTarget || typeof publishDxgiWindow!=="function") return invalid;
        if (owningDeviceLost) return removed;
        const snapshot=await device.snapshotTexture2D(surface.texture,surface.producer);
        try {
          return !owningDeviceLost && snapshot.device===device.device && snapshot.throughSerial>=surface.producer &&
            snapshot.bitmap.width===surface.width && snapshot.bitmap.height===surface.height &&
            publishDxgiWindow(snapshot.bitmap) ? 0 : removed;
        } finally { snapshot.bitmap.close(); }
      }
      if (publishSnapshot) {
        const published=await publishSnapshot({
          device:device.device,producer:surface.producer,rect,
          capture:()=>device.snapshotTexture2D(surface.texture,surface.producer),
        });
        return published ? 0 : removed;
      }
      const serial=await device.presentTexture2D(surface.texture);
      const complete=await device.waitForSerial(serial);
      if (complete<serial) throw Error("DXGI present fence did not reach its submission");
      if (didPresent) {
        const snapshot={owner:device,source:surface.texture,rect,producer:surface.producer,serial,complete};
        let callbackLive=true;
        try {
          await didPresent({...snapshot,retainSource(){
            if (!callbackLive) throw Error("DXGI renderer source can only be retained during publish");
            ++surface.consumers;
            let released=false;
            return {...snapshot,async release(){
              if (released) return;
              released=true;
              --surface.consumers;
              await retire(surface);
            }};
          }});
        } finally { callbackLive=false; }
      }
      return 0;
    }
    return invalid;
  }
  let closing;
  function transfer(request) {
    if (closing) return Promise.resolve(removed);
    // Guests on different threads must not interleave attach, object
    // destruction and a pending asynchronous renderer submission.
    const operation=tail.then(()=>dispatch(request)).catch(error=>{
      if (error.code==="invalid-input" || error.code==="unsupported") return invalid;
      if (error.code==="invalid-resource" || error.code==="device-lost") return removed;
      if (error.code==="busy") return noMemory;
      throw error;
    });
    tail=operation.catch(()=>{});
    return operation;
  }
  // A terminated process cannot send the usual COM releases. Wait for
  // submitted work before dropping its last references to GPU objects.
  transfer.dispose=()=>closing??=tail.then(async()=>{
    unsubscribe?.();
    markLost();
    const retiring=[];
    for (const resource of resources.values()) {
      resource.guest=false;
      retiring.push(retire(resource));
    }
    resources.clear();
    await Promise.allSettled(retiring);
  });
  return transfer;
}

// Guest resource numbers are process-local. The broker supplies the pid and
// status word independently of the request payload copied from guest memory.
export function bindDxgiProcesses(device,{snapshots,...options}) {
  const sessions=new Map(),listeners=new Set();
  let lost=false;
  function notifyLoss() {
    lost=true;
    for (const notify of listeners) notify();
    listeners.clear();
  }
  Promise.resolve(device.lost).then(notifyLoss,notifyLoss);
  function subscribeLoss(notify) {
    if (lost) notify();
    else listeners.add(notify);
    return ()=>listeners.delete(notify);
  }
  function transfer({pid,d3d11Status,...request}) {
    if (!Number.isInteger(pid) || pid<=0) return Promise.resolve(invalid);
    let session=sessions.get(pid);
    if (!session) {
      if (lost || request.command!==open) return Promise.resolve(removed);
      // Snapshot ids are group-wide so a committed DComp tree can outlive
      // its producer. Only that producer can submit or drop a fresh token.
      const tokens=new Set();
      const local=snapshots && {
        async freeze(...args) {
          const id=await snapshots.freeze(...args);
          if (id) tokens.add(id);
          return id;
        },
        drop(id) { return tokens.delete(id) && snapshots.drop(id); },
      };
      const send=bindDxgiTestDevice(device,{...options,subscribeLoss,snapshots:local,statusWord:d3d11Status});
      sessions.set(pid,session={send,tokens});
    }
    return session.send(request);
  }
  function accepts(pid,ids) {
    const session=sessions.get(pid);
    return [...ids].every(id=>session?.tokens.has(id)) && !!snapshots?.accepts(ids);
  }
  async function releaseProcess(pid) {
    const session=sessions.get(pid);
    if (!session) return;
    sessions.delete(pid);
    await session.send.dispose();
    for (const id of session.tokens) snapshots.drop(id);
  }
  function dispose() {
    notifyLoss();
    return Promise.all([...sessions.keys()].map(releaseProcess));
  }
  return {transfer,accepts,releaseProcess,dispose};
}
