// WebGPU transport for Execute's graphics device contract. A renderer worker can
// own this backend and its OffscreenCanvas without putting guest pointers on the wire.
import { GraphicsError, bcFormats, fixtureTriangleRange, textureRows } from "./contract.js";

const formats = Object.freeze(["rgba8unorm", "bgra8unorm"]);
const sampledFormats = Object.freeze([...formats,"rgba8unorm-srgb","bgra8unorm-srgb"]);
const roundUp = (value, multiple) => Math.ceil(value / multiple) * multiple;
const extent = ({width, height}) => [width, height, 1];

export async function createWebGpuBackend({
  canvas,
  canvasFormat = "rgba8unorm",
  adapterOptions,
  renderTargetClear = false,
  vertexBufferProbe,
  fixtureTriangle=false,
  compressedTextures=false,
  browserDevice,
  paint2D,
  gpu = globalThis.navigator?.gpu,
} = {}) {
  if (!gpu) throw new GraphicsError("unsupported", "WebGPU is unavailable");
  if (canvas && !formats.includes(canvasFormat)) {
    throw new GraphicsError("unsupported", "Unsupported WebGPU canvas format");
  }
  let adapter;
  try {
    adapter = await gpu.requestAdapter(adapterOptions);
  } catch (cause) {
    throw new GraphicsError("backend-failure", "WebGPU adapter request failed", {cause});
  }
  if (!adapter) throw new GraphicsError("unsupported", "No WebGPU adapter was found");

  const context = canvas?.getContext("webgpu");
  if (canvas && !context) {
    throw new GraphicsError("unsupported", "Could not create a WebGPU canvas context");
  }
  let device;
  try {
    const requiredFeatures=[];
    if (browserDevice && adapter.features?.has("timestamp-query")) requiredFeatures.push("timestamp-query");
    if (fixtureTriangle && adapter.features?.has("depth32float-stencil8")) requiredFeatures.push("depth32float-stencil8");
    if (fixtureTriangle && adapter.features?.has("dual-source-blending")) requiredFeatures.push("dual-source-blending");
    if (compressedTextures && adapter.features?.has("texture-compression-bc")) {
      requiredFeatures.push("texture-compression-bc");
      if (adapter.features.has("texture-compression-bc-sliced-3d")) requiredFeatures.push("texture-compression-bc-sliced-3d");
    }
    if (fixtureTriangle && adapter.features?.has("texture-component-swizzle")) requiredFeatures.push("texture-component-swizzle");
    // WebGPU grants its default limits unless the client requests more.
    // Keep D3D11 textures within both the adapter and feature level 11.0.
    const requiredLimits={};
    if (browserDevice && adapter.limits) {
      for (const [limit,maximum] of [["maxTextureDimension2D",16384],["maxTextureArrayLayers",2048]]) {
        if (adapter.limits[limit]) requiredLimits[limit]=Math.min(adapter.limits[limit],maximum);
      }
    }
    const descriptor={};
    if (requiredFeatures.length) descriptor.requiredFeatures=requiredFeatures;
    if (Object.keys(requiredLimits).length) descriptor.requiredLimits=requiredLimits;
    device = await adapter.requestDevice(Object.keys(descriptor).length ? descriptor : undefined);
  } catch (cause) {
    throw new GraphicsError("backend-failure", "WebGPU device request failed", {cause});
  }

  browserDevice?.(device);
  const {queue, limits} = device;
  const {COPY_SRC, COPY_DST, RENDER_ATTACHMENT} = GPUTextureUsage;
  const volumeMipPipelines=new Map();
  let volumeMipModule,volumeMipSampler;
  let terminalError;
  let disposed = false;
  // Draws are submitted before the next write on this queue. Streamed
  // vertices and indices can share one allocation for the device lifetime.
  let inlineBuffer;
  let videoPipeline,videoSampler,videoParams;
  let captureCanvas, captureContext, captureFormat, captureAlpha;
  // GPU loss is an irreversible transition. Unexpected asynchronous WebGPU
  // errors also retire this narrow backend rather than allowing silent bad data.
  const lost = device.lost.then((info) => {
    terminalError ??= new GraphicsError("device-lost", info.message || "WebGPU device lost");
    return terminalError;
  });
  device.addEventListener("uncapturederror", (event) => {
    event.preventDefault();
    terminalError ??= new GraphicsError("backend-failure", event.error.message, {cause: event.error});
    device.destroy();
  });

  if (context) {
    try {
      device.pushErrorScope("validation");
      try {
        context.configure({
          device,
          format: canvasFormat,
          usage: COPY_DST | RENDER_ATTACHMENT,
          alphaMode: "premultiplied",
        });
      } finally {
        const problem = await device.popErrorScope();
        if (problem) {
          throw new GraphicsError("backend-failure", problem.message, {cause: problem});
        }
      }
    } catch (error) {
      device.destroy();
      throw error;
    }
  }

  function assertActive() {
    if (terminalError) throw terminalError;
  }

  async function readTexture(texture, region) {
    assertActive();
    const {depth=1,z=0,mipLevel=0}=region;
    const {block,rowBytes,rows:rowsPerImage}=textureRows(texture.format,region.width,region.height);
    const rows=rowsPerImage*depth;
    const paddedPitch = roundUp(rowBytes, 256);
    const size = paddedPitch * rows;
    if (size > limits.maxBufferSize) {
      throw new GraphicsError("unsupported", "WebGPU readback exceeds maximum buffer size");
    }
    const buffer = device.createBuffer({
      size,
      usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ,
    });
    try {
      const encoder = device.createCommandEncoder();
      encoder.copyTextureToBuffer(
        {texture: texture.gpuTexture, origin: [region.x,region.y,z],mipLevel},
        {buffer, bytesPerRow: paddedPitch,rowsPerImage},
        block ? [roundUp(region.width,4),roundUp(region.height,4),depth] : [region.width,region.height,depth],
      );
      queue.submit([encoder.finish()]);
      await buffer.mapAsync(GPUMapMode.READ);
      assertActive();
      const padded = new Uint8Array(buffer.getMappedRange());
      if (paddedPitch===rowBytes) return padded.slice();
      const result = new Uint8Array(rowBytes * rows);
      for (let row = 0; row < rows; row++) {
        result.set(padded.subarray(row * paddedPitch, row * paddedPitch + rowBytes), row * rowBytes);
      }
      return result;
    } catch (cause) {
      assertActive();
      throw new GraphicsError("backend-failure", "WebGPU readback failed", {cause});
    } finally {
      buffer.destroy();
    }
  }

  function submitCopy(source, destination, copyExtent) {
    assertActive();
    const encoder = device.createCommandEncoder();
    encoder.copyTextureToTexture(source, destination, copyExtent);
    queue.submit([encoder.finish()]);
  }

  const textureFormats=browserDevice ? [...sampledFormats,"r8unorm","rg8unorm"] : sampledFormats;
  return {
    backend: "webgpu",
    ...(browserDevice && device.importExternalTexture ? {videoBlt} : {}),
    ...(paint2D ? {paint2D} : {}),
    adapterKind: adapter.info?.isFallbackAdapter === true ? "software" : "unspecified",
    maxTextureDimension2D: limits.maxTextureDimension2D,
    maxTextureArrayLayers: limits.maxTextureArrayLayers,
    maxTextureDimension3D: limits.maxTextureDimension3D,
    volumeTextureFormats:[...sampledFormats,"r8unorm","rg8unorm","r16float","rg16float","rgba16float",
      ...(device.features?.has("texture-component-swizzle") ? ["a8unorm"] : []),
      ...(compressedTextures && device.features?.has("texture-compression-bc-sliced-3d") ? bcFormats : [])],
    textureFormats: compressedTextures && device.features?.has("texture-compression-bc") ? [...textureFormats,...bcFormats] : textureFormats,
    ...(renderTargetClear ? {renderTargetFormats:formats} : {}),
    ...(context ? {presentTextureFormat: canvasFormat, presentTexture2D} : {}),
    adapterInfo: {
      vendor: adapter.info?.vendor ?? "",
      architecture: adapter.info?.architecture ?? "",
      device: adapter.info?.device ?? "",
      description: adapter.info?.description ?? "",
      isFallbackAdapter: adapter.info?.isFallbackAdapter ?? null,
    },
    lost,
    ...(typeof OffscreenCanvas==="function" ? {snapshotTexture2D,opaqueTextureSnapshots:true} : {}),
    ...(browserDevice ? {
      freezeCompositionTexture(texture) {
        assertActive();
        const {width,height,format}=texture;
        const gpuTexture=device.createTexture({size:[width,height],format,
          usage:COPY_DST|GPUTextureUsage.TEXTURE_BINDING});
        try {
          submitCopy({texture:texture.gpuTexture},{texture:gpuTexture},extent(texture));
          return {width,height,gpuTexture,close:()=>gpuTexture.destroy()};
        } catch (error) {
          gpuTexture.destroy();
          throw error;
        }
      },
    } : {}),
    ...(renderTargetClear ? {clearTexture2D,clearTexture3D,generateVolumeMips} : {}),
    ...(fixtureTriangle && renderTargetClear && (vertexBufferProbe || browserDevice) ? {drawFixtureTriangles} : {}),
    ...(browserDevice ? {
      createGeometryBuffer(bytes,index) {
        return createBuffer(bytes,index ? GPUBufferUsage.INDEX : GPUBufferUsage.VERTEX,4194304,index ? 2 : 4);
      },
      destroyIndexBuffer({gpuBuffer}) { gpuBuffer.destroy(); },
    } : {}),
    ...(typeof vertexBufferProbe==="function" || browserDevice ? {
      createImmutableVertexBuffer,...(vertexBufferProbe ? {probeVertexBuffer} : {}),
      destroyVertexBuffer({gpuBuffer}) { gpuBuffer.destroy(); },
    } : {}),
    createTexture2D({width, height, format, renderTarget, mipLevelCount=1, arrayLayerCount=1, sampleCount=1}) {
      assertActive();
      if (renderTarget && (!renderTargetClear || !formats.includes(format))) {
        throw new GraphicsError("unsupported", "WebGPU render target profile is unavailable");
      }
      return {
        width, height, format, renderTarget,
        ...(sampleCount===4 ? {multisample:device.createTexture({
          size:[width,height],format,sampleCount,usage:RENDER_ATTACHMENT,
        })} : {}),
        gpuTexture: device.createTexture({
          size: [width, height, arrayLayerCount],
          ...(mipLevelCount>1 ? {mipLevelCount} : {}),
          format,
          usage: COPY_SRC | COPY_DST | (renderTarget ? RENDER_ATTACHMENT : 0) |
            (renderTarget || browserDevice ? GPUTextureUsage.TEXTURE_BINDING : 0),
        }),
      };
    },
    createTexture3D({width,height,depth,format,mipLevelCount,renderTarget=false}) {
      assertActive();
      if (renderTarget && !renderTargetClear) throw new GraphicsError("unsupported","Volume targets are disabled");
      return {width,height,depth,format,renderTarget,gpuTexture:device.createTexture({
        dimension:"3d",size:[width,height,depth],format:format==="a8unorm" ? "r8unorm" : format,mipLevelCount,
        usage:COPY_SRC|COPY_DST|GPUTextureUsage.TEXTURE_BINDING|(renderTarget ? RENDER_ATTACHMENT : 0),
      })};
    },
    uploadTexture3D(texture,{x,y,z,width,height,depth,mipLevel},{data,bytesPerRow,bytesPerSlice}) {
      assertActive();
      // D3D pitches are independent byte counts. WebGPU expresses the
      // distance between slices as a whole number of pitched rows.
      const {block,rowBytes,rows}=textureRows(texture.format,width,height);
      const alignment=block || rowBytes/width;
      if ((depth>1 && bytesPerSlice%bytesPerRow) || ((rows>1 || depth>1) && bytesPerRow%alignment)) {
        const packed=new Uint8Array(rowBytes*rows*depth);
        for (let slice=0;slice<depth;slice++) for (let j=0;j<rows;j++) {
          const start=slice*bytesPerSlice+j*bytesPerRow;
          packed.set(data.subarray(start,start+rowBytes),(slice*rows+j)*rowBytes);
        }
        data=packed;
        bytesPerRow=rowBytes;
        bytesPerSlice=rows*rowBytes;
      }
      const layout=depth>1 ? {bytesPerRow,rowsPerImage:bytesPerSlice/bytesPerRow} :
        rows>1 ? {bytesPerRow} : {};
      queue.writeTexture({texture:texture.gpuTexture,origin:[x,y,z],mipLevel},
        data,layout,block ? [roundUp(width,4),roundUp(height,4),depth] : [width,height,depth]);
    },
    destroyTexture(texture) {
      texture.multisample?.destroy();
      texture.gpuTexture.destroy();
    },
    uploadTexture2D(texture, region, {data, bytesPerRow}) {
      assertActive();
      // queue.writeTexture accepts arbitrary byte pitches, unlike an encoded
      // buffer-to-texture copy. It snapshots the supplied view at submission.
      const {block,rowBytes,rows}=textureRows(texture.format,region.width,region.height);
      if (rows > 1 && bytesPerRow > 0xffffffff) {
        throw new GraphicsError("invalid-input", "WebGPU texture row pitch exceeds 32 bits");
      }
      // WebGPU copies whole physical blocks, including the right/bottom
      // padding of a small mip. D3D permits arbitrary source row padding.
      if (block && rows>1 && bytesPerRow%block) {
        const packed=new Uint8Array(rows*rowBytes);
        for (let y=0;y<rows;y++) packed.set(data.subarray(y*bytesPerRow,y*bytesPerRow+rowBytes),y*rowBytes);
        data=packed;
        bytesPerRow=rowBytes;
      }
      queue.writeTexture(
        {texture: texture.gpuTexture, origin: [region.x,region.y,region.arrayLayer ?? 0],
          ...(region.mipLevel ? {mipLevel:region.mipLevel} : {})},
        data,
        rows === 1 ? {} : {bytesPerRow},
        block ? [roundUp(region.width,4),roundUp(region.height,4),1] : extent(region),
      );
    },
    copyTexture2D(source, destination, region, destinationOrigin) {
      submitCopy(
        {texture: source.gpuTexture, origin: [region.x, region.y, 0]},
        {texture: destination.gpuTexture, origin: [destinationOrigin.x, destinationOrigin.y, 0]},
        extent(region),
      );
    },
    copyTexture3D(source,destination,region,origin) {
      const {block}=textureRows(source.format,region.width,region.height);
      submitCopy(
        {texture:source.gpuTexture,mipLevel:region.mipLevel,origin:[region.x,region.y,region.z]},
        {texture:destination.gpuTexture,mipLevel:origin.mipLevel,origin:[origin.x,origin.y,origin.z]},
        block ? [roundUp(region.width,4),roundUp(region.height,4),region.depth] :
          [region.width,region.height,region.depth],
      );
    },
    readTexture2D:readTexture,
    readTexture3D:readTexture,
    async waitForIdle() {
      assertActive();
      try {
        await queue.onSubmittedWorkDone();
      } catch (cause) {
        assertActive();
        throw new GraphicsError("backend-failure", "WebGPU submission failed", {cause});
      }
      assertActive();
    },
    dispose() {
      if (disposed) return;
      disposed = true;
      terminalError ??= new GraphicsError("device-lost", "WebGPU backend disposed");
      try {
        context?.unconfigure();
        captureContext?.unconfigure();
      } finally {
        device.destroy();
      }
    },
  };

  function createImmutableVertexBuffer(bytes) {
    return createBuffer(bytes,GPUBufferUsage.VERTEX,65536,4);
  }

  function createBuffer(bytes,usage,maxSize,alignment) {
    assertActive();
    // WebGPU requires mapped allocations to be four-byte aligned even for
    // an odd number of 16-bit indices. Keep the true span for validation.
    const size=Math.ceil(bytes.byteLength/4)*4;
    if (size>limits.maxBufferSize || size>maxSize || !size || bytes.byteLength%alignment) {
      throw new GraphicsError("unsupported","Unsupported geometry buffer size");
    }
    const gpuBuffer=device.createBuffer({
      size,usage,mappedAtCreation:true,
    });
    try {
      new Uint8Array(gpuBuffer.getMappedRange()).set(bytes);
      gpuBuffer.unmap();
      return {gpuBuffer,byteLength:bytes.byteLength};
    } catch (error) {
      gpuBuffer.destroy();
      throw error;
    }
  }

  function probeVertexBuffer(resource) {
    assertActive();
    if (resource.byteLength!==48) throw new GraphicsError("unsupported","Probe requires three float4 vertices");
    return vertexBufferProbe({device,...resource,snapshotTexture2D});
  }

  function colorAttachment(texture) {
    const view=texture.gpuTexture.createView();
    return texture.multisample ? {view:texture.multisample.createView(),resolveTarget:view} : {view};
  }

  function drawFixtureTriangles(texture,buffer,offset,first,count,pipeline,state) {
    assertActive();
    if (!texture.renderTarget) throw new GraphicsError("invalid-input","Invalid triangle attachment");
    if (state?.index?.inline || state?.inlineVertices) {
      const gpuBuffer=inlineBuffer??=device.createBuffer({
        size:65536,usage:GPUBufferUsage.VERTEX|GPUBufferUsage.INDEX|GPUBufferUsage.COPY_DST,
      });
      queue.writeBuffer(gpuBuffer,0,buffer);
      buffer={gpuBuffer,byteLength:state.inlineVertices ? buffer.byteLength : state.index.offset};
    }
    const boundBytes=state?.generated ? 0 : state?.index || state?.instanceFirst ? buffer.byteLength-offset :
      fixtureTriangleRange(buffer.byteLength,offset,first,count,state?.stride,state?.topology);
    const encoder=device.createCommandEncoder();
    // Without SV_RenderTargetArrayIndex the rasterizer addresses the
    // first slice of the bound view. Keep the entire volume GPU-resident.
    const volume=state?.volumeTarget;
    const pass=encoder.beginRenderPass({colorAttachments:[{
      ...(volume ? {view:volumeView(texture,volume.mipLevel),depthSlice:volume.firstSlice}
        : colorAttachment(texture)),loadOp:"load",storeOp:"store",
    }],depthStencilAttachment:state?.depth ? {
      view:state.depth.createView(),depthLoadOp:"load",depthStoreOp:"store",
      ...(state.depth.format==="depth32float" ? {} : {stencilLoadOp:"load",stencilStoreOp:"store"}),
    } : undefined});
    pass.setPipeline(pipeline);
    if (state?.stencilReference!==undefined) pass.setStencilReference(state.stencilReference);
    if (state?.bindings) pass.setBindGroup(0,state.bindings);
    if (state?.images) pass.setBindGroup(0,state.textureBindings(state.images));
    if (state?.scissor) {
      const {left,top,right,bottom}=state.scissor;
      pass.setScissorRect(left,top,right-left,bottom-top);
    }
    if (state?.viewport) pass.setViewport(...state.viewport);
    else if (volume) pass.setViewport(0,0,Math.max(1,texture.width>>>volume.mipLevel),
      Math.max(1,texture.height>>>volume.mipLevel),0,1);
    else pass.setViewport(0,0,texture.width,texture.height,0,1);
    if (!state?.generated) pass.setVertexBuffer(0,buffer.gpuBuffer,offset,boundBytes);
    state?.streams?.forEach(({buffer:stream,offset},j)=>{
      const binding=state.inlineVertices ? buffer : stream;
      pass.setVertexBuffer(j+1,binding.gpuBuffer,offset,binding.byteLength-offset);
    });
    const instances=state?.instances ?? {count:1,first:0};
    if (state?.index) {
      const {buffer:indices,width,offset:start,base}=state.index;
      if (state.index.inline) pass.setIndexBuffer(inlineBuffer,width===2 ? "uint16" : "uint32",start,count*width);
      else pass.setIndexBuffer(indices.gpuBuffer,width===2 ? "uint16" : "uint32",start,
        Math.floor((indices.byteLength-start)/width)*width);
      pass.drawIndexed(count,instances.count,first,base,instances.first);
    } else pass.draw(count,instances.count,first,instances.first);
    pass.end();
    queue.submit([encoder.finish({label:"Execute D3D11 Draw"})]);
  }

  function volumeView(texture,mipLevel) {
    return texture.gpuTexture.createView({dimension:"3d",baseMipLevel:mipLevel,mipLevelCount:1});
  }

  // Restrict the source and destination to different mips of the same
  // volume. Trilinear filtering samples the previous level at each output
  // texel center, even after a narrow dimension has reached one texel.
  function generateVolumeMips(texture,{baseMipLevel,mipLevelCount}) {
    assertActive();
    if (!texture.renderTarget) throw new GraphicsError("unsupported","Texture has no render attachment");
    const {format}=texture;
    let pipeline=volumeMipPipelines.get(format);
    if (!pipeline) {
      volumeMipModule??=device.createShaderModule({code:`
        struct Output {
          @builtin(position) position: vec4f,
          @location(0) @interpolate(flat) slice: u32,
        }
        @vertex fn vertex(@builtin(vertex_index) i: u32, @builtin(instance_index) slice: u32) -> Output {
          let xy = vec2f(f32((i << 1u) & 2u), f32(i & 2u));
          return Output(vec4f(2.0 * xy - vec2f(1.0), 0.0, 1.0), slice);
        }
        @group(0) @binding(0) var parent: texture_3d<f32>;
        @group(0) @binding(1) var filterSampler: sampler;
        @fragment fn fragment(input: Output) -> @location(0) vec4f {
          let size = max(vec3u(1u), textureDimensions(parent) / vec3u(2u));
          let uvw = vec3f(input.position.xy, f32(input.slice) + 0.5) / vec3f(size);
          return textureSampleLevel(parent, filterSampler, uvw, 0.0);
        }`});
      volumeMipSampler??=device.createSampler({minFilter:"linear",magFilter:"linear"});
      pipeline=device.createRenderPipeline({layout:"auto",
        vertex:{module:volumeMipModule,entryPoint:"vertex"},
        fragment:{module:volumeMipModule,entryPoint:"fragment",targets:[{format}]}});
      volumeMipPipelines.set(format,pipeline);
    }
    const encoder=device.createCommandEncoder();
    let parent=volumeView(texture,baseMipLevel);
    for (let mip=baseMipLevel+1;mip<baseMipLevel+mipLevelCount;mip++) {
      const view=volumeView(texture,mip);
      const bindings=device.createBindGroup({layout:pipeline.getBindGroupLayout(0),
        entries:[{binding:0,resource:parent},{binding:1,resource:volumeMipSampler}]});
      const depth=Math.max(1,texture.depth>>>mip);
      for (let depthSlice=0;depthSlice<depth;depthSlice++) {
        const pass=encoder.beginRenderPass({colorAttachments:[{view,depthSlice,loadOp:"clear",storeOp:"store"}]});
        pass.setPipeline(pipeline);
        pass.setBindGroup(0,bindings);
        pass.draw(3,1,0,depthSlice);
        pass.end();
      }
      parent=view;
    }
    queue.submit([encoder.finish({label:"Execute D3D11 Generate Volume Mips"})]);
  }

  function clearTexture3D(texture,color,{firstSlice,sliceCount,mipLevel}) {
    assertActive();
    if (!texture.renderTarget) throw new GraphicsError("unsupported","Texture has no render attachment");
    const encoder=device.createCommandEncoder(),view=volumeView(texture,mipLevel);
    for (let depthSlice=firstSlice;depthSlice<firstSlice+sliceCount;depthSlice++)
      encoder.beginRenderPass({colorAttachments:[{view,depthSlice,loadOp:"clear",storeOp:"store",clearValue:color}]}).end();
    queue.submit([encoder.finish({label:"Execute D3D11 Clear Volume"})]);
  }

  function clearTexture2D(texture, color) {
    assertActive();
    if (!texture.renderTarget) throw new GraphicsError("unsupported", "Texture has no render attachment");
    const encoder=device.createCommandEncoder();
    const pass=encoder.beginRenderPass({colorAttachments:[{
      ...colorAttachment(texture),loadOp:"clear",storeOp:"store",clearValue:color,
    }]});
    pass.end();
    queue.submit([encoder.finish({label:"Execute D3D11 Clear"})]);
  }

  function videoBlt(target,{frame,rects,background}) {
    assertActive();
    const [x,y,r,b,dx,dy,dr,db,tx,ty,tr,tb]=rects;
    const left=Math.max(0,tx),top=Math.max(0,ty);
    const right=Math.min(target.width,tr),bottom=Math.min(target.height,tb);
    if (left>=right || top>=bottom) return;
    if (!videoPipeline) {
      const module=device.createShaderModule({label:"Execute D3D11 video processor",code:`
        struct Params { src:vec4f, dst:vec4f, bg:vec4f, size:vec2f }
        @group(0) @binding(0) var video:texture_external;
        @group(0) @binding(1) var filtering:sampler;
        @group(0) @binding(2) var<uniform> params:Params;
        @vertex fn vs(@builtin(vertex_index) id:u32) -> @builtin(position) vec4f {
          let xy=vec2f(f32((id<<1u)&2u),f32(id&2u));
          return vec4f(xy*2.0-1.0,0.0,1.0);
        }
        @fragment fn fs(@builtin(position) p:vec4f) -> @location(0) vec4f {
          let t=(p.xy-params.dst.xy)/params.dst.zw;
          let s=params.src;
          let pos=clamp(mix(s.xy,s.zw,t),s.xy+0.5,s.zw-0.5);
          let color=textureSampleBaseClampToEdge(video,filtering,pos/params.size);
          return select(params.bg,color,all(t>=vec2f(0.0)) && all(t<vec2f(1.0)));
        }`});
      videoPipeline=device.createRenderPipeline({layout:"auto",vertex:{module,entryPoint:"vs"},
        fragment:{module,entryPoint:"fs",targets:[{format:"bgra8unorm"}]}});
      videoSampler=device.createSampler({minFilter:"linear",magFilter:"linear"});
      videoParams=device.createBuffer({size:64,usage:GPUBufferUsage.UNIFORM|GPUBufferUsage.COPY_DST});
    }
    queue.writeBuffer(videoParams,0,new Float32Array([x,y,r,b,dx,dy,dr-dx,db-dy,...background,
      frame.displayWidth,frame.displayHeight,0,0]));
    const group=device.createBindGroup({layout:videoPipeline.getBindGroupLayout(0),entries:[
      {binding:0,resource:device.importExternalTexture({source:frame})},
      {binding:1,resource:videoSampler},{binding:2,resource:{buffer:videoParams}},
    ]});
    const encoder=device.createCommandEncoder();
    const pass=encoder.beginRenderPass({colorAttachments:[{view:target.gpuTexture.createView(),
      loadOp:"load",storeOp:"store"}]});
    pass.setPipeline(videoPipeline);
    pass.setBindGroup(0,group);
    pass.setScissorRect(left,top,right-left,bottom-top);
    pass.draw(3);
    pass.end();
    queue.submit([encoder.finish({label:"Execute VideoProcessorBlt"})]);
  }

  async function snapshotTexture2D(texture,alphaMode="premultiplied") {
    assertActive();
    if (!captureCanvas) {
      const candidate=new OffscreenCanvas(texture.width,texture.height);
      const ctx=candidate.getContext("webgpu");
      if (!ctx) throw new GraphicsError("unsupported","WebGPU snapshot canvas is unavailable");
      captureCanvas=candidate;
      captureContext=ctx;
    }
    if (captureCanvas.width!==texture.width) captureCanvas.width=texture.width;
    if (captureCanvas.height!==texture.height) captureCanvas.height=texture.height;
    if (captureFormat!==texture.format || captureAlpha!==alphaMode) {
      captureContext.configure({device,format:texture.format,usage:COPY_DST|RENDER_ATTACHMENT,alphaMode});
      captureFormat=texture.format;
      captureAlpha=alphaMode;
    }

    // Submit the same-device GPU copy and transfer the canvas drawing buffer
    // in the same turn. No staging buffer, JS-visible pixels, or mapAsync.
    // WebGPU orders this copy after preceding updates of the same texture.
    submitCopy({texture:texture.gpuTexture},{texture:captureContext.getCurrentTexture()},extent(texture));
    const bitmap=captureCanvas.transferToImageBitmap();
    // The D3D11 presenter and its frozen texture use this same GPU queue.
    // The bitmap already owns the transferred canvas image. Neither handoff
    // requires the CPU to drain every outstanding command for every frame.
    // Explicit D3D fences are still handled by waitForSerial.
    if (browserDevice) return bitmap;
    try {
      await queue.onSubmittedWorkDone();
      assertActive();
      return bitmap;
    } catch (error) {
      bitmap.close();
      assertActive();
      throw error;
    }
  }

  function presentTexture2D(texture) {
    assertActive();
    if (texture.format !== canvasFormat) {
      throw new GraphicsError("unsupported", "WebGPU presentation requires the configured canvas format");
    }
    if (texture.width !== canvas.width || texture.height !== canvas.height) {
      throw new GraphicsError("invalid-input", "WebGPU presentation requires a canvas-sized texture");
    }
    const destination = context.getCurrentTexture();
    // Same-device texture-to-texture copy. The compositor consumes the canvas
    // image directly; this never maps a staging buffer on the CPU.
    submitCopy({texture: texture.gpuTexture}, {texture: destination}, extent(texture));
  }
}
