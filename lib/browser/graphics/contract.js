// Private resource/submission contract for the first browser graphics backends.
// This is not the guest ABI, the renderer worker transport, or a public API.
export const GRAPHICS_CONTRACT_VERSION = 1;

// A viewport transforms clip coordinates. Unlike the scissor, it can
// extend past the attachment. The guest also checks its feature level.
export function validD3D11Viewport(viewport) {
  if (!Array.isArray(viewport) || viewport.length!==6 || !viewport.every(Number.isFinite)) return false;
  const [x,y,width,height,minDepth,maxDepth]=viewport;
  return x>=-32768 && y>=-32768 && width>0 && height>0 && width<=16384 && height<=16384 &&
    x+width<=32767 && y+height<=32767 && minDepth>=0 && minDepth<=maxDepth && maxDepth<=1;
}

export const GraphicsErrorCode = Object.freeze({
  INVALID_INPUT: "invalid-input",
  INVALID_RESOURCE: "invalid-resource",
  UNSUPPORTED: "unsupported",
  DEVICE_LOST: "device-lost",
  BACKEND_FAILURE: "backend-failure",
});

export class GraphicsError extends Error {
  constructor(code, message, options) {
    super(message, options);
    this.name = "GraphicsError";
    this.code = code;
  }
}

const {INVALID_INPUT, INVALID_RESOURCE, UNSUPPORTED, DEVICE_LOST, BACKEND_FAILURE} = GraphicsErrorCode;
const maxWord = 0xffffffff;
// These helpers are also compiled into the classic process/server workers.
// A BC mip keeps its logical dimensions, even below a single 4x4 block.
export function dxgiBcFormat(selector) {
  switch (selector) {
    case 71: return "bc1-rgba-unorm";
    case 72: return "bc1-rgba-unorm-srgb";
    case 74: return "bc2-rgba-unorm";
    case 75: return "bc2-rgba-unorm-srgb";
    case 77: return "bc3-rgba-unorm";
    case 78: return "bc3-rgba-unorm-srgb";
  }
}

export const bcFormats=Object.freeze([71,72,74,75,77,78].map(dxgiBcFormat));

// The Wine decoder takes a block family. The GPU handles the transfer
// function after decompression and before filtering in either path.
export function bcFamily(format) {
  switch (format) {
    case "bc1-rgba-unorm": case "bc1-rgba-unorm-srgb": return 1;
    case "bc2-rgba-unorm": case "bc2-rgba-unorm-srgb": return 2;
    case "bc3-rgba-unorm": case "bc3-rgba-unorm-srgb": return 3;
    default: return 0;
  }
}

// Formats that can be copied one texel at a time by the volume path.
// Keep this self-contained for the classic workers emitted by build.js.
export function texelSize(format) {
  switch (format) {
    case "a8unorm": case "r8unorm": return 1;
    case "rg8unorm": case "r16float": return 2;
    case "rgba8unorm": case "bgra8unorm": case "rg16float":
    case "rgba8unorm-srgb": case "bgra8unorm-srgb": return 4;
    case "rgba16float": return 8;
    default: return 0;
  }
}

export function textureRows(format,width,height) {
  const family=bcFamily(format), block=family===1 ? 8 : family ? 16 : 0;
  return {block,rowBytes:block ? Math.ceil(width/4)*block : width*(texelSize(format) || 4),rows:block ? Math.ceil(height/4) : height};
}

const formats = new Set(["rgba8unorm", "bgra8unorm", "rgba8unorm-srgb", "bgra8unorm-srgb", "r8unorm", "rg8unorm", ...bcFormats]);
const methods = ["createTexture2D", "destroyTexture", "uploadTexture2D", "copyTexture2D", "readTexture2D"];
const optionalMethods = [
  "videoBlt",
  "createTexture3D", "uploadTexture3D", "copyTexture3D", "readTexture3D", "clearTexture3D", "generateVolumeMips",
  "presentTexture2D", "snapshotTexture2D", "clearTexture2D", "legacy9Scissor", "legacy9Viewport", "legacy9ColorWrite", "legacy9Blend", "legacy9Flip", "legacy9Clear", "legacy9Draw", "legacy9DrawXYZ", "legacy9Fixed", "legacy9Readback", "legacy9DrawVertexBuffer",
  "createGeometryBuffer", "createImmutableVertexBuffer", "destroyVertexBuffer", "probeVertexBuffer", "drawFixtureTriangles",
  "createImmutableIndexBuffer", "createImmutableIndexBuffer32", "destroyIndexBuffer", "legacy9DrawIndexed", "legacy9DrawIndexedStrip", "waitForIdle", "dispose",
];
const validCodes = new Set(Object.values(GraphicsErrorCode));
const claimedRenderers = new WeakSet();
let nextDeviceId = 1;

function requireValue(ok, code, message) {
  if (!ok) throw new GraphicsError(code, message);
}

function uint(value, min, max) {
  return Number.isSafeInteger(value) && value >= min && value <= max;
}

export function dxtFamily(format) {
  switch (format) {
    case 0x31545844: return 1;
    case 0x32545844: case 0x33545844: return 2;
    case 0x34545844: case 0x35545844: return 3;
    default: return 0;
  }
}

// Also compiled into the classic workers by build.js. A mip chain may
// end at any complete level. Uncompressed rows use DWORD pitch. The
// largest valid payload is the full 4096 x 4096 chain at 4 bytes/pixel.
export function fixedMipLayout(kind,width,height,length) {
  if (!Number.isInteger(width) || !Number.isInteger(height) || !Number.isSafeInteger(length) ||
      width<1 || width>4096 || height<1 || height>4096 || length<=0) return;
  const bc=dxtFamily(kind);
  const bpp=kind===21 || kind===22 ? 4 : [23,25,26].includes(kind) ? 2 :
    kind===28 || kind===50 ? 1 : 0;
  if (!bc && !bpp) return;
  const levels=[];
  for (let offset=0;;) {
    const size=bc ? Math.ceil(width/4)*Math.ceil(height/4)*(bc===1 ? 8 : 16) :
      ((width*bpp+3)&~3)*height;
    levels.push({width,height,offset,size});
    offset+=size;
    if (offset===length) return levels;
    if (offset>length || (width===1 && height===1)) return;
    width=Math.max(1,width>>1);
    height=Math.max(1,height>>1);
  }
}

export function validFixedUpload(name,kind,dims,length) {
  if (!Number.isInteger(name) || name<=0 || name>0x7fffffff ||
      !Number.isInteger(dims) || dims<0 || dims>0xffffffff ||
      !Number.isInteger(length) || length<=0) return false;
  // Buffers have no dimensions. Only the D3DUSAGE_DYNAMIC hint is legal.
  if (kind===1 || kind===2 || kind===3)
    return (dims===0 || dims===0x200) && length<=67108864 && length%(kind===2 ? 2 : 4)===0;
  return !!fixedMipLayout(kind,dims&0xffff,dims>>>16,length);
}

export function validD3D11Count(count,topology="triangle-list") {
  if (!Number.isSafeInteger(count) || count<1) return false;
  switch (topology) {
    case "triangle-list": return count%3===0;
    case "triangle-strip": return count>=3;
    case "line-list": return count%2===0;
    case "line-strip": return count>=2;
    case "point-list": return true;
    default: return false;
  }
}

// Immutable fixture buffers and larger, snapshotted D3D11 geometry.
export function fixtureTriangleRange(bytes,offset,first,count,stride=16,topology) {
  requireValue(uint(bytes,4,4194304) && bytes%4===0 && uint(offset,0,bytes) && offset%4===0,
    INVALID_INPUT,"Fixture triangle buffer byte offset is invalid");
  requireValue(uint(stride,4,2048) && !(stride%4),INVALID_INPUT,"Invalid vertex stride");
  const available=Math.floor((bytes-offset)/stride);
  requireValue(uint(first,0,available) && validD3D11Count(count,topology) && count<=available-first,
    INVALID_INPUT,"Invalid D3D11 vertex range");
  return (first+count)*stride;
}

// Validate the complete indexed span against the same immutable bytes that
// populated the GPU buffer. The base vertex is signed in D3D11.
function indexedRange(vertices,offset,stride,indices,index,first,count,additional,topology,instanceFirst) {
  const {width,base,offset:start}=index;
  const bytes=indices.byteLength;
  requireValue(uint(offset,0,vertices) && offset%4===0 && uint(stride,4,2048) && stride%4===0 &&
    (width===2 || width===4) && uint(start,0,bytes) && start%width===0 &&
    Number.isInteger(base) && base>=-0x80000000 && base<=0x7fffffff &&
    uint(first,0,Math.floor((bytes-start)/width)) &&
    validD3D11Count(count,topology) && count<=Math.floor((bytes-start)/width)-first,
    INVALID_INPUT,"Invalid indexed D3D11 span");
  const Index=width===2 ? Uint16Array : Uint32Array;
  const elements=new Index(indices.buffer,indices.byteOffset+start+first*width,count);
  const capacity=instanceFirst ? additional : Math.min(additional,Math.floor((vertices-offset)/stride));
  const restart=topology==="triangle-strip" || topology==="line-strip" ? (width===2 ? 0xffff : maxWord) : -1;
  for (let i=0;i<count;i++) {
    if (elements[i]===restart) continue;
    const vertex=elements[i]+base;
    if (vertex<0 || vertex>=capacity) throw new GraphicsError(INVALID_INPUT,"Index outside the vertex buffer");
  }
}

// Single non-indexed triangle from a D3D9 stream of XYZRHW|DIFFUSE.
export function legacy9VertexSpan(bytes,offset,first) {
  requireValue(uint(bytes,60,65536) && uint(offset,0,bytes-60) && offset%4===0 &&
    uint(first,0,Math.floor((bytes-offset-60)/20)),
    INVALID_INPUT,"Legacy FVF stream range is invalid");
  return offset+first*20;
}

export function legacy9IndexSpan(vertexBytes,indexBytes,range,indexWidth=2) {
  const {attrib,indexOffset}=legacy9IndexedSpan(vertexBytes,indexBytes,range,indexWidth,3);
  return {attrib,indexOffset};
}

export function legacy9StripSpan(vertexBytes,indexBytes,range,indexWidth=2) {
  const primitives=range?.primitives;
  requireValue(uint(primitives,1,16),INVALID_INPUT,"Legacy indexed strip primitive count is invalid");
  return legacy9IndexedSpan(vertexBytes,indexBytes,range,indexWidth,primitives+2);
}

function legacy9IndexedSpan(vertexBytes,indexBytes,range,indexWidth,elements) {
  const {offset,base,min,count,start}=range??{};
  const indexLimit=indexWidth===2 ? 0xffff : maxWord;
  requireValue((indexWidth===2 || indexWidth===4) && uint(vertexBytes,60,65536) &&
    uint(indexBytes,elements*indexWidth,65536) && indexBytes%indexWidth===0 &&
    uint(offset,0,vertexBytes-60) && offset%4===0 &&
    uint(base,-0x80000000,0x7fffffff) && uint(min,0,indexLimit) && uint(count,1,indexLimit+1-min) &&
    uint(start,0,Math.floor((indexBytes-elements*indexWidth)/indexWidth)),INVALID_INPUT,"Legacy indexed triangle range is invalid");
  const attrib=offset+base*20, first=base+min;
  // WebGL2 has no core baseVertex. A safely translated attribute origin
  // preserves exact D3D9 index addressing without copying/rebasing indices.
  requireValue(attrib>=0 && first>=0 && first+count<=Math.floor((vertexBytes-offset)/20),
    INVALID_INPUT,"Legacy base vertex or declared range cannot be represented");
  return {attrib,indexOffset:start*indexWidth,elements};
}

// A D3D9 scissor is a signed RECT, not a validated copy/upload region.
export function legacy9ScissorState(value) {
  const {enabled,left,top,right,bottom}=value??{};
  requireValue(typeof enabled==="boolean" &&
    [left,top,right,bottom].every(coord=>uint(coord,-0x80000000,0x7fffffff)),
    INVALID_INPUT,"Legacy scissor requires a Boolean and signed RECT");
  return {enabled,left,top,right,bottom};
}

export function validateLegacy9ColorWrite(mode,mask) {
  requireValue((mode===1 || mode===2) && uint(mask,0,mode===1 ? 0 : 15),
    INVALID_INPUT,"Invalid legacy color-write query or D3DCOLORWRITEENABLE mask");
}

export function legacy9ViewportState(value,width,height) {
  // The current color-only profile supports positive integer viewports
  // contained by its owning backbuffer. No depth fields travel on this wire.
  const {x,y,width:w,height:h}=value??{};
  requireValue(uint(x,0,width-1) && uint(y,0,height-1) &&
    uint(w,1,width-x) && uint(h,1,height-y),INVALID_INPUT,"Legacy viewport is outside its backbuffer");
  return {x,y,width:w,height:h};
}

export function validateLegacy9Vertex(data,offset,width,height) {
  const x=data.getFloat32(offset,true), y=data.getFloat32(offset+4,true), z=data.getFloat32(offset+8,true);
  requireValue(Number.isFinite(x) && Number.isFinite(y) && x>=0 && x<width &&
    y>=0 && y<height && z>=0 && z<=1 && data.getFloat32(offset+12,true)===1,
    INVALID_INPUT,"Legacy FVF vertex is outside the pretransformed fixture profile");
}

export function validateLegacy9Vertices(data,start,width,height) {
  for (let i=start;i<start+60;i+=20) validateLegacy9Vertex(data,i,width,height);
}

function asRectangle(rect, width, height) {
  requireValue(rect != null && uint(rect.x, 0, width) && uint(rect.y, 0, height) &&
    uint(rect.width, 1, width-rect.x) && uint(rect.height, 1, height-rect.y),
    INVALID_INPUT, "Texture rectangle must be nonempty and inside its texture");
  return Object.freeze({x:rect.x, y:rect.y, width:rect.width, height:rect.height});
}

function asVolumeBox(box,desc) {
  const {mipLevel=0,z,depth}=box ?? {};
  requireValue(uint(mipLevel,0,desc.mipLevelCount-1),INVALID_INPUT,"Invalid volume mip");
  const size=n=>Math.max(1,n>>>mipLevel);
  const rect=asRectangle(box,size(desc.width),size(desc.height));
  requireValue(validBlockBox(desc.format,rect.x,rect.y,rect.width,rect.height,size(desc.width),size(desc.height)),
    INVALID_INPUT,"Compressed regions must cover complete blocks or reach the mip edge");
  requireValue(uint(z,0,size(desc.depth)-1) && uint(depth,1,size(desc.depth)-z),
    INVALID_INPUT,"Volume region exceeds depth");
  return Object.freeze({...rect,z,depth,mipLevel});
}

function asOrigin(origin, width, height, region) {
  requireValue(origin != null && uint(origin.x, 0, width-region.width) &&
    uint(origin.y, 0, height-region.height), INVALID_INPUT, "Texture copy does not fit its destination");
  return Object.freeze({x:origin.x, y:origin.y});
}

function byteLength(rowBytes, rowCount, pitch) {
  // There is no pitch padding after the final row. Guard the arithmetic
  // independently of the capability limit advertised by a backend.
  const bytes = (rowCount-1)*pitch + rowBytes;
  requireValue(Number.isSafeInteger(bytes), INVALID_INPUT, "Texture staging span is too large");
  return bytes;
}

// This bound is shared by the guest and both sides of the worker transport.
// Array layers do not shrink with the mip level. Volume depth does.
export function validVolume(width,height,depth,mipLevelCount,format) {
  return Number.isInteger(width) && width>0 && width<=2048 &&
    Number.isInteger(height) && height>0 && height<=2048 &&
    Number.isInteger(depth) && depth>0 && depth<=2048 && width*height*depth<=16777216 &&
    width*height*depth*texelSize(format)<=67108864 &&
    Number.isInteger(mipLevelCount) && mipLevelCount>0 &&
    mipLevelCount<=32-Math.clz32(Math.max(width,height,depth));
}

export function validVolumeFormat(format,width,height) {
  return texelSize(format)>0 ||
    !!textureRows(format,0,0).block && !(width%4 || height%4);
}

export function validBlockBox(format,x,y,width,height,mipWidth,mipHeight) {
  return !textureRows(format,0,0).block || !(x%4 || y%4 ||
    (width%4 && x+width!==mipWidth) || (height%4 && y+height!==mipHeight));
}

export function volumeSpan(width,height,depth,bytesPerRow,bytesPerSlice,format) {
  const {rowBytes,rows}=textureRows(format,width,height);
  if (!validVolume(width,height,depth,1,format) ||
      !Number.isInteger(bytesPerRow) || bytesPerRow<rowBytes || bytesPerRow>0xffffffff ||
      !Number.isInteger(bytesPerSlice) || bytesPerSlice<0 || bytesPerSlice>0xffffffff) return 0;
  const slice=(rows-1)*bytesPerRow+rowBytes;
  if (depth>1 && bytesPerSlice<slice) return 0;
  const span=(depth-1)*bytesPerSlice+slice;
  return span<=67108864 ? span : 0;
}

export function volumeTargetFormat(format) {
  return ["rgba8unorm","bgra8unorm","r8unorm","rg8unorm","r16float","rg16float","rgba16float"].includes(format);
}

export function validMipRange(levels,view) {
  const {baseMipLevel,mipLevelCount}=view ?? {};
  return Number.isInteger(baseMipLevel) && baseMipLevel>=0 && Number.isInteger(mipLevelCount) &&
    mipLevelCount>=2 && baseMipLevel+mipLevelCount<=levels;
}

export function validVolumeTarget(depth,levels,view) {
  const {mipLevel,firstSlice,sliceCount}=view ?? {};
  return Number.isInteger(mipLevel) && mipLevel>=0 && mipLevel<levels &&
    Number.isInteger(firstSlice) && firstSlice>=0 && Number.isInteger(sliceCount) && sliceCount>0 &&
    firstSlice+sliceCount<=Math.max(1,depth>>>mipLevel);
}

export function volumeLevel(texture,mipLevel) {
  if (!texture?.volumeDepth || !Number.isInteger(mipLevel) || mipLevel<0 || mipLevel>=texture.mipLevelCount) return;
  const size=n=>Math.max(1,n>>>mipLevel);
  const width=size(texture.width),height=size(texture.height),depth=size(texture.volumeDepth);
  const {rowBytes,rows}=textureRows(texture.format,width,height);
  return {width,height,depth,bytes:rowBytes*rows*depth};
}

// D3D11's copy descriptor contains two mip indices and independent XYZ
// origins. Validate it against the issued resources at both boundaries.
export function volumeCopy(source,target,bytes) {
  if (!(bytes instanceof Uint8Array) || bytes.byteLength!==44 || !source?.volumeDepth ||
      source.format!==target?.format) return;
  const words=new DataView(bytes.buffer,bytes.byteOffset,44);
  const field=i=>words.getUint32(i*4,true);
  const w=field(4),h=field(5),d=field(6);
  if (!w || !h || !d || (source===target && field(0)===field(7))) return;
  function box(texture,start) {
    const mipLevel=field(start),size=volumeLevel(texture,mipLevel);
    const x=field(start+1),y=field(start+2),z=field(start+3);
    if (!size || x+w>size.width || y+h>size.height || z+d>size.depth ||
        !validBlockBox(texture.format,x,y,w,h,size.width,size.height)) return;
    return {mipLevel,x,y,z,width:w,height:h,depth:d};
  }
  const src=box(source,0),dst=box(target,7);
  if (src && dst) return [src,dst];
}

export function validVolumeUpload(texture,box,width,height,bytesPerRow,length) {
  if (!texture?.volumeDepth || !box || box.format!==texture.format ||
      !Number.isInteger(box.mipLevel) || box.mipLevel<0 || box.mipLevel>=texture.mipLevelCount) return false;
  const fits=(start,n,size)=>Number.isInteger(start) && start>=0 && start+n<=Math.max(1,size>>>box.mipLevel);
  return length>0 && volumeSpan(width,height,box.depth,bytesPerRow,box.bytesPerSlice,box.format)===length &&
    validBlockBox(box.format,box.x,box.y,width,height,Math.max(1,texture.width>>>box.mipLevel),
      Math.max(1,texture.height>>>box.mipLevel)) &&
    fits(box.x,width,texture.width) && fits(box.y,height,texture.height) && fits(box.z,box.depth,texture.volumeDepth);
}

function asUpload(upload, region, description) {
  const {block,rowBytes,rows}=textureRows(description.format,region.width,region.height);
  if (block) {
    const {x,y,width,height,mipLevel=0}=region;
    const w=Math.max(1,description.width>>>mipLevel),h=Math.max(1,description.height>>>mipLevel);
    requireValue(validBlockBox(description.format,x,y,width,height,w,h),
      INVALID_INPUT,"Compressed uploads must cover complete blocks or reach the mip edge");
  }
  requireValue(upload?.data instanceof Uint8Array && uint(upload.bytesPerRow, rowBytes, Number.MAX_SAFE_INTEGER),
    INVALID_INPUT, "Texture upload requires byte data and a pitch at least as wide as one row");
  const required = region.depth===undefined ? byteLength(rowBytes, rows, upload.bytesPerRow) :
    volumeSpan(region.width,region.height,region.depth,upload.bytesPerRow,upload.bytesPerSlice,description.format);
  requireValue(required>0, INVALID_INPUT, "Invalid volume slice pitch or size");
  requireValue(upload.data.byteLength >= required, INVALID_INPUT, "Texture upload byte span is too short");
  const view = new Uint8Array(upload.data.buffer, upload.data.byteOffset, required);
  // An independently owned staging buffer may be shared with a producer.
  // Once called, the backend sees only this span and a stable private copy
  // for shared input. The producer still owns publication/synchronization.
  const data = typeof SharedArrayBuffer !== "undefined" && view.buffer instanceof SharedArrayBuffer
    ? new Uint8Array(view) : view;
  return Object.freeze({data, bytesPerRow:upload.bytesPerRow,
    ...(region.depth===undefined ? {} : {bytesPerSlice:upload.bytesPerSlice})});
}

export function createGraphicsDevice(renderer) {
  requireValue(renderer != null && typeof renderer === "object" &&
    (renderer.backend === "webgl2" || renderer.backend === "webgpu"),
    INVALID_INPUT, "A concrete WebGL2 or WebGPU backend is required");
  const {backend, maxTextureDimension2D, presentTextureFormat} = renderer;
  const maxTextureArrayLayers=renderer.maxTextureArrayLayers ?? 256;
  requireValue(uint(maxTextureArrayLayers,1,maxWord), INVALID_INPUT, "Invalid backend array layer limit");
  requireValue(uint(maxTextureDimension2D, 1, maxWord), INVALID_INPUT, "Invalid backend texture dimension limit");
  const advertised = renderer.textureFormats ?? ["rgba8unorm"];
  requireValue(Array.isArray(advertised) && advertised.length && advertised.every(format => formats.has(format)),
    INVALID_INPUT, "Invalid backend texture formats");
  const textureFormats = Object.freeze([...new Set(advertised)]);
  // Some 3D formats need a component swizzle and cannot be offered as
  // render targets or ordinary 2D textures by the same renderer.
  const volumes=renderer.volumeTextureFormats ?? textureFormats.filter(f=>texelSize(f)>0);
  requireValue(Array.isArray(volumes) && volumes.every(format=>texelSize(format)>0 || bcFormats.includes(format)),
    INVALID_INPUT,"Invalid backend volume formats");
  const volumeTextureFormats=Object.freeze([...new Set(volumes)]);
  const advertisedTargets=renderer.renderTargetFormats ??
    (typeof renderer.clearTexture2D==="function" && textureFormats.includes("bgra8unorm") ? ["bgra8unorm"] : []);
  requireValue(Array.isArray(advertisedTargets) && advertisedTargets.every(format=>textureFormats.includes(format)) &&
    (!advertisedTargets.length || typeof renderer.clearTexture2D==="function"), INVALID_INPUT,
    "Invalid backend render target formats");
  const renderTargetFormats=Object.freeze([...new Set(advertisedTargets)]);
  requireValue(presentTextureFormat === undefined || textureFormats.includes(presentTextureFormat),
    INVALID_INPUT, "The backend presentation format must be an advertised texture format");
  for (const name of methods)
    requireValue(typeof renderer[name] === "function", INVALID_INPUT, `Missing graphics backend method: ${name}`);
  for (const name of optionalMethods)
    requireValue(renderer[name] === undefined || typeof renderer[name] === "function",
      INVALID_INPUT, `Invalid graphics backend method: ${name}`);
  requireValue(renderer.lost === undefined || typeof renderer.lost?.then === "function",
    INVALID_INPUT, "Backend loss must be a promise");
  requireValue(nextDeviceId <= maxWord, BACKEND_FAILURE, "Graphics device identities exhausted");
  requireValue(!claimedRenderers.has(renderer), INVALID_INPUT, "Graphics backend already has a device");
  claimedRenderers.add(renderer);
  const deviceId = nextDeviceId++;
  function allocateLegacyIndices(data,indexWidth,operation) {
    requireLive();
    requireValue(backend==="webgl2",UNSUPPORTED,"Legacy indexed fixture needs WebGL2");
    requireValue(data instanceof Uint8Array && uint(data.byteLength,3*indexWidth,65536) && data.byteLength%indexWidth===0,
      INVALID_INPUT,"Unsupported legacy index buffer byte size");
    return allocate("indexbuffer",{byteLength:data.byteLength,indexWidth},operation,[new Uint8Array(data)]);
  }

  const live = new Map(), free = [], pending = new Set();
  let nextSlot = 1, submitted = 0, completed = 0, completion = null, lost = null, disposed = false;

  function lose(reason) {
    if (lost) return;
    lost = reason instanceof GraphicsError && reason.code === DEVICE_LOST ? reason :
      new GraphicsError(DEVICE_LOST, reason?.message || "Graphics device was lost", {cause:reason});
    live.clear();
    free.length = 0;
    for (const reject of pending) reject(lost);
    pending.clear();
  }
  if (renderer.lost) Promise.resolve(renderer.lost).then(lose, lose);

  function requireLive() {
    if (lost) throw lost;
  }

  function failure(name, error) {
    if (error instanceof GraphicsError && validCodes.has(error.code)) {
      if (error.code === DEVICE_LOST) lose(error);
      return error;
    }
    return new GraphicsError(BACKEND_FAILURE, `Graphics backend failed: ${name}`, {cause:error});
  }

  function invoke(name, args) {
    requireValue(typeof renderer[name] === "function", UNSUPPORTED, `Graphics operation is not supported: ${name}`);
    try {
      return renderer[name](...args);
    } catch (error) {
      throw failure(name, error);
    }
  }

  function invokeSync(name, args) {
    const result = invoke(name, args);
    if (result && typeof result.then === "function") {
      // Do not misreport an asynchronous return as accepted/submitted.
      Promise.resolve(result).catch(() => {});
      throw new GraphicsError(BACKEND_FAILURE, `Graphics backend must submit synchronously: ${name}`);
    }
    return result;
  }

  function invokeAsync(name, args, discard) {
    return new Promise((resolve, reject) => {
      pending.add(reject);
      let result;
      try {
        result = invoke(name, args);
        requireValue(name !== "waitForIdle" || typeof result?.then === "function", BACKEND_FAILURE,
          "Graphics backend must return an actual fence promise");
      } catch (error) {
        pending.delete(reject);
        reject(error);
        return;
      }
      Promise.resolve(result).then(value => {
        pending.delete(reject);
        if (lost) {
          discard?.(value);
          reject(lost);
        } else resolve(value);
      }, error => {
        pending.delete(reject);
        reject(failure(name,error));
      });
    });
  }

  function submit(name, args) {
    requireValue(submitted < Number.MAX_SAFE_INTEGER, BACKEND_FAILURE, "Graphics submission serial exhausted");
    invokeSync(name, args);
    return ++submitted;
  }

  function lookup(handle, type="texture2d") {
    if (handle?.device === deviceId && handle.type === type &&
        uint(handle.slot, 1, maxWord) && uint(handle.generation, 1, maxWord)) {
      const record = live.get(handle.slot);
      if (record?.generation === handle.generation && record.type===type) return record;
    }
    throw new GraphicsError(INVALID_RESOURCE, "Resource handle is stale, invalid, or owned by another device");
  }

  function uncompressed(handle) {
    const texture=lookup(handle);
    requireValue(!bcFormats.includes(texture.description.format),UNSUPPORTED,"Compressed textures are sample-only");
    return texture;
  }

  function allocate(type, description, method, args) {
    const reusable = free.at(-1);
    requireValue(reusable || nextSlot <= maxWord, BACKEND_FAILURE, "Graphics resource slots exhausted");
    const resource = invokeSync(method, args);
    requireValue(resource != null && (typeof resource === "object" || typeof resource === "function"),
      BACKEND_FAILURE, "Graphics backend returned no resource object");
    if (reusable) free.pop();
    const {slot,generation} = reusable ?? {slot:nextSlot++,generation:1};
    live.set(slot, {slot,generation,type,description,resource});
    return Object.freeze({device:deviceId,slot,generation,type});
  }

  function release(handle,type,method) {
    requireLive();
    const {resource,slot,generation} = lookup(handle,type);
    const serial = submit(method,[resource]);
    live.delete(slot);
    if (generation < maxWord) free.push({slot,generation:generation+1});
    return serial;
  }

  async function waitForSerial(serial) {
    requireLive();
    requireValue(uint(serial, 1, submitted), INVALID_INPUT, "Graphics serial has not been submitted");
    while (serial > completed) {
      requireLive();
      if (!completion) {
        const through = submitted;
        // A single real fence covers work already submitted at the call.
        // Later submissions never inherit its completion automatically.
        completion = invokeAsync("waitForIdle", []).then(() => {
          requireLive();
          completed = Math.max(completed,through);
        }).finally(() => { completion = null; });
      }
      await completion;
    }
  }

  return Object.freeze({
    version: GRAPHICS_CONTRACT_VERSION,
    deviceId, backend, maxTextureDimension2D, maxTextureArrayLayers, textureFormats, volumeTextureFormats, renderTargetFormats, presentTextureFormat,
    get isLost() { return !!lost; },
    get submittedSerial() { return submitted; },
    get completedSerial() { return completed; },

    createTexture2D(desc) {
      requireLive();
      requireValue(desc != null && uint(desc.width, 1, maxTextureDimension2D) &&
        uint(desc.height, 1, maxTextureDimension2D), INVALID_INPUT,
        "Texture dimensions must be positive integers within device limits");
      requireValue(textureFormats.includes(desc.format), UNSUPPORTED, "Texture format is not supported");
      if (bcFormats.includes(desc.format)) {
        requireValue(backend==="webgpu" && !desc.renderTarget,UNSUPPORTED,"Compressed textures are sample-only");
        requireValue(!(desc.width%4 || desc.height%4),INVALID_INPUT,"Base level must contain complete blocks");
      }
      requireValue(desc.renderTarget===undefined || typeof desc.renderTarget==="boolean",
        INVALID_INPUT,"Invalid texture render-target flag");
      requireValue(!desc.renderTarget || renderTargetFormats.includes(desc.format),
        UNSUPPORTED,"Device does not support this render target");
      requireValue(desc.legacy9Alpha===undefined || typeof desc.legacy9Alpha==="boolean",
        INVALID_INPUT,"Invalid D3D9 alpha flag");
      requireValue(!desc.legacy9Alpha || (backend==="webgl2" && desc.format==="rgba8unorm"),
        UNSUPPORTED,"D3D9 back buffer alpha requires WebGL2 RGBA8");
      const {mipLevelCount=1,arrayLayerCount=1}=desc;
      const chain=mipLevelCount!==1 || arrayLayerCount!==1;
      requireValue(uint(mipLevelCount,1,32-Math.clz32(Math.max(desc.width,desc.height))) &&
        uint(arrayLayerCount,1,maxTextureArrayLayers),
        INVALID_INPUT,"Invalid texture subresource dimensions");
      requireValue(!chain || (backend==="webgpu" && !desc.renderTarget),
        UNSUPPORTED,"Mip chains require a sampled WebGPU texture");
      requireValue(desc.sampleCount===undefined || desc.sampleCount===1 ||
        (desc.sampleCount===4 && backend==="webgpu" && desc.renderTarget &&
          (desc.format==="bgra8unorm" || desc.format==="rgba8unorm")),
        UNSUPPORTED,"Unsupported multisample texture");
      const description = Object.freeze({width:desc.width, height:desc.height, format:desc.format,
        ...(desc.sampleCount===4 ? {sampleCount:4} : {}),
        ...(chain ? {mipLevelCount,arrayLayerCount} : {}),
        ...(desc.legacy9Alpha ? {legacy9Alpha:true} : {}),
        ...(desc.renderTarget ? {renderTarget:true} : {})});
      return allocate("texture2d",description,"createTexture2D",[description]);
    },
    createTexture3D(desc) {
      requireLive();
      requireValue(backend==="webgpu" && renderer.createTexture3D && renderer.uploadTexture3D,
        UNSUPPORTED,"The backend does not support volume textures");
      const {width,height,depth,format,mipLevelCount=1,renderTarget=false}=desc ?? {};
      const limit=renderer.maxTextureDimension3D ?? 2048;
      requireValue(validVolume(width,height,depth,mipLevelCount,format) && Math.max(width,height,depth)<=limit &&
        typeof renderTarget==="boolean" && desc.arrayLayerCount===undefined,INVALID_INPUT,"Invalid volume texture dimensions");
      requireValue(!renderTarget || (renderer.clearTexture3D && volumeTargetFormat(format)),
        UNSUPPORTED,"Unsupported volume render target format");
      requireValue(volumeTextureFormats.includes(format),
        UNSUPPORTED,"Unsupported volume texture format");
      requireValue(validVolumeFormat(format,width,height),INVALID_INPUT,"Invalid compressed volume dimensions");
      const description=Object.freeze({width,height,depth,format,mipLevelCount,...(renderTarget ? {renderTarget} : {})});
      return allocate("texture3d",description,"createTexture3D",[description]);
    },
    destroyTexture(handle) {
      return release(handle,handle?.type==="texture3d" ? "texture3d" : "texture2d","destroyTexture");
    },
    createGeometryBuffer(data,index) {
      requireLive();
      requireValue(backend==="webgpu" && renderer.createGeometryBuffer,UNSUPPORTED,"D3D11 streams unavailable");
      requireValue(data instanceof Uint8Array && typeof index==="boolean" &&
        uint(data.byteLength,1,4194304) && data.byteLength%(index ? 2 : 4)===0,
        INVALID_INPUT,"Invalid D3D11 stream");
      const bytes=new Uint8Array(data);
      return allocate(index ? "indexbuffer" : "vertexbuffer",
        {byteLength:bytes.byteLength,indexData:index ? bytes : undefined},"createGeometryBuffer",[bytes,index]);
    },
    createImmutableVertexBuffer(data) {
      requireLive();
      requireValue(data instanceof Uint8Array && data.byteLength>0 &&
        data.byteLength<=65536 && !(data.byteLength%4),INVALID_INPUT,"Unsupported vertex buffer byte size");
      // No shared/view aliasing survives this call.
      return allocate("vertexbuffer",{byteLength:data.byteLength},"createImmutableVertexBuffer",
        [new Uint8Array(data)]);
    },
    destroyVertexBuffer(handle) {
      return release(handle,"vertexbuffer","destroyVertexBuffer");
    },
    createImmutableIndexBuffer(data) {
      return allocateLegacyIndices(data,2,"createImmutableIndexBuffer");
    },
    createImmutableIndexBuffer32(data) {
      return allocateLegacyIndices(data,4,"createImmutableIndexBuffer32");
    },
    destroyIndexBuffer(handle) {
      return release(handle,"indexbuffer","destroyIndexBuffer");
    },
    async probeVertexBuffer(handle) {
      requireLive();
      const {resource}=lookup(handle,"vertexbuffer");
      const isBitmap=value=>typeof ImageBitmap==="function" && value instanceof ImageBitmap;
      const discard=value=>{ if (isBitmap(value)) value.close(); };
      const bitmap=await invokeAsync("probeVertexBuffer",[resource],discard);
      if (lost || !isBitmap(bitmap) || bitmap.width!==8 || bitmap.height!==8) {
        discard(bitmap);
        if (lost) throw lost;
        throw new GraphicsError(BACKEND_FAILURE,"Invalid vertex buffer probe snapshot");
      }
      return {bitmap};
    },
    uploadTexture2D(handle, rect, data) {
      requireLive();
      const {resource,description} = lookup(handle);
      const {mipLevel=0,arrayLayer=0}=rect ?? {};
      requireValue(uint(mipLevel,0,(description.mipLevelCount ?? 1)-1) &&
        uint(arrayLayer,0,(description.arrayLayerCount ?? 1)-1),INVALID_INPUT,"Invalid texture subresource");
      const region=asRectangle(rect,Math.max(1,description.width>>>mipLevel),Math.max(1,description.height>>>mipLevel));
      const target=mipLevel || arrayLayer ? {...region,mipLevel,arrayLayer} : region;
      return submit("uploadTexture2D", [resource,target,asUpload(data,target,description)]);
    },
    uploadTexture3D(handle,box,data) {
      requireLive();
      const {resource,description}=lookup(handle,"texture3d");
      const region=asVolumeBox(box,description);
      return submit("uploadTexture3D",[resource,region,asUpload(data,region,description)]);
    },
    copyTexture3D(source,destination,box,origin) {
      requireLive();
      const src=lookup(source,"texture3d"),dst=lookup(destination,"texture3d");
      const region=asVolumeBox(box,src.description);
      const {width,height,depth}=region;
      const target=asVolumeBox({...origin,width,height,depth},dst.description);
      requireValue(src!==dst || region.mipLevel!==target.mipLevel,UNSUPPORTED,"Cannot copy within one volume mip");
      requireValue(src.description.format===dst.description.format,UNSUPPORTED,"Volume copy requires the same format");
      return submit("copyTexture3D",[src.resource,dst.resource,region,target]);
    },
    async readTexture3D(handle,box) {
      requireLive();
      const {resource,description}=lookup(handle,"texture3d");
      const region=asVolumeBox(box,description);
      const data=await invokeAsync("readTexture3D",[resource,region]);
      requireLive();
      const {rowBytes,rows}=textureRows(description.format,region.width,region.height);
      requireValue(data instanceof Uint8Array && data.byteLength===rowBytes*rows*region.depth,
        BACKEND_FAILURE,"Graphics backend returned an invalid volume buffer");
      return data;
    },
    legacy9Scissor(target,state) {
      requireLive();
      const output=lookup(target);
      requireValue(backend==="webgl2" && output.description.format==="rgba8unorm",UNSUPPORTED,"Legacy fixture needs WebGL2 RGBA8");
      return submit("legacy9Scissor",[output.resource,legacy9ScissorState(state)]);
    },
    legacy9Flip(target,spare,discardDepth) {
      requireLive();
      const output=lookup(target), next=lookup(spare);
      requireValue(backend==="webgl2" && output.description.format==="rgba8unorm",UNSUPPORTED,"D3D9 flip requires WebGL2 RGBA8");
      requireValue(typeof discardDepth==="boolean" && output.description.format===next.description.format &&
        output.description.width===next.description.width && output.description.height===next.description.height,
        INVALID_INPUT,"Mismatched D3D9 swap buffers");
      const serial=submit("legacy9Flip",[output.resource,next.resource,discardDepth]);
      // A synchronous image swap cannot complete earlier GPU work.
      if (renderer.cpuOnlyLegacy9Flip===true && completed===serial-1) completed=serial;
      return serial;
    },
    legacy9Blend(target,enabled,source,dest,op) {
      requireLive();
      const output=lookup(target);
      requireValue(backend==="webgl2" && output.description.format==="rgba8unorm",UNSUPPORTED,"D3D9 blend requires WebGL2 RGBA8");
      requireValue(typeof enabled==="boolean" && uint(source,1,11) && uint(dest,1,10) && uint(op,1,5),
        INVALID_INPUT,"Invalid D3D9 blend factors or equation");
      return submit("legacy9Blend",[output.resource,enabled,source,dest,op]);
    },
    legacy9ColorWrite(target,mode,mask) {
      requireLive();
      const output=lookup(target);
      requireValue(backend==="webgl2" && output.description.format==="rgba8unorm",UNSUPPORTED,"Legacy fixture needs WebGL2 RGBA8");
      validateLegacy9ColorWrite(mode,mask);
      // Query attests target/device liveness, without enqueueing draw work.
      if (mode===1) { invokeSync("legacy9ColorWrite",[output.resource,mode,mask]); return; }
      return submit("legacy9ColorWrite",[output.resource,mode,mask]);
    },
    legacy9Viewport(target,state) {
      requireLive();
      const output=lookup(target);
      requireValue(backend==="webgl2" && output.description.format==="rgba8unorm",UNSUPPORTED,"Legacy fixture needs WebGL2 RGBA8");
      return submit("legacy9Viewport",[output.resource,
        legacy9ViewportState(state,output.renderWidth??output.description.width,output.renderHeight??output.description.height)]);
    },
    legacy9Clear(target,color,clear) {
      requireLive();
      const output=lookup(target);
      requireValue(backend==="webgl2" && output.description.format==="rgba8unorm",UNSUPPORTED,"Legacy fixture needs WebGL2 RGBA8");
      requireValue(uint(color,0,maxWord),INVALID_INPUT,"Invalid legacy clear color");
      if (clear === undefined) return submit("legacy9Clear",[output.resource,color]);
      const {flags,depth,stencil}=clear ?? {};
      requireValue(uint(flags,2,7) && Number.isFinite(depth) && depth>=0 && depth<=1 && uint(stencil,0,255),
        INVALID_INPUT,"Invalid D3D9 depth/stencil clear");
      return submit("legacy9Clear",[output.resource,color,{flags,depth,stencil}]);
    },
    legacy9Draw(target,bytes) {
      requireLive();
      const output=lookup(target);
      requireValue(backend==="webgl2" && output.description.format==="rgba8unorm",UNSUPPORTED,"Legacy fixture needs WebGL2 RGBA8");
      requireValue(bytes instanceof Uint8Array && bytes.byteLength===60,INVALID_INPUT,"Expected three legacy FVF vertices");
      const snapshot=new Uint8Array(bytes);
      validateLegacy9Vertices(new DataView(snapshot.buffer),0,output.description.width,output.description.height);
      return submit("legacy9Draw",[output.resource,snapshot]);
    },
    async legacy9Readback(target,name,width,height) {
      requireLive();
      const output=lookup(target);
      requireValue(backend==="webgl2" && output.description.format==="rgba8unorm",
        UNSUPPORTED,"D3D9 readback requires WebGL2 RGBA8");
      requireValue(uint(name,0,0x7fffffff) && uint(width,1,4096) && uint(height,1,4096) &&
        (name || (width===output.description.width && height===output.description.height)),
        INVALID_INPUT,"Invalid D3D9 readback shape");
      const bytes=await invokeAsync("legacy9Readback",[output.resource,name,width,height]);
      requireLive();
      requireValue(bytes instanceof Uint8Array && bytes.byteLength===width*height*4,
        BACKEND_FAILURE,"Invalid D3D9 readback length");
      return bytes;
    },
    legacy9Fixed(target,command,name,kind,dims,bytes) {
      requireLive();
      const output=lookup(target);
      requireValue(backend==="webgl2" && output.description.format==="rgba8unorm",
        UNSUPPORTED,"Fixed-function D3D9 requires WebGL2 RGBA8");
      if (command===24) {
        const w=dims&65535,h=dims>>>16;
        requireValue(bytes===undefined && uint(name,0,0x7fffffff) && uint(dims,0,0xffffffff) &&
          (name ? (kind===21 || kind===22 || kind===75) && uint(w,1,4096) && uint(h,1,4096) : !dims && (kind===0 || kind===75)),
          INVALID_INPUT,"Invalid D3D9 render texture");
        const serial=submit("legacy9Fixed",[output.resource,command,name,kind,dims]);
        if (kind!==75) { output.renderWidth=w||undefined; output.renderHeight=h||undefined; }
        return serial;
      }
      if (command===25) {
        requireValue(uint(name,1,0x7fffffff) && uint(kind,1,3) && bytes instanceof Uint8Array &&
          bytes.byteLength>0 && uint(dims,0,67108864-bytes.byteLength) &&
          !((dims|bytes.byteOffset|bytes.byteLength)&(kind===2 ? 1 : 3)),
          INVALID_INPUT,"Invalid D3D9 buffer update");
        return submit("legacy9Fixed",[output.resource,command,name,kind,dims,bytes]);
      }
      const upload=command===21, release=command===22, draw=command===23;
      requireValue((upload || release || draw) && uint(name,draw ? 0 : 1,draw ? 0 : 0x7fffffff) &&
        (upload ? validFixedUpload(name,kind,dims,bytes?.byteLength) : kind===0 && dims===0) &&
        (release ? bytes===undefined : bytes instanceof Uint8Array && !(bytes.byteOffset&3) &&
          (!draw || bytes.byteLength===1808 || bytes.byteLength===1904)),
        INVALID_INPUT,"Invalid D3D9 fixed-function command");
      return submit("legacy9Fixed",[output.resource,command,name,kind,dims,bytes]);
    },
    legacy9DrawXYZ(target,bytes,depthMode) {
      requireLive();
      const output=lookup(target);
      requireValue(backend==="webgl2" && output.description.format==="rgba8unorm",UNSUPPORTED,"D3D9 needs WebGL2 RGBA8");
      const size=bytes?.byteLength-192;
      requireValue(bytes instanceof Uint8Array && size>0 && size<=65536 && !(size%48) &&
        (depthMode===0 || depthMode===1 || depthMode===3),INVALID_INPUT,"Invalid D3D9 XYZ triangle list");
      const snapshot=new Uint8Array(bytes);
      const view=new DataView(snapshot.buffer);
      for (let i=0;i<snapshot.length;i+=4) {
        if (i>=192 && i%16===12) continue; // packed D3DCOLOR
        requireValue(Number.isFinite(view.getFloat32(i,true)),INVALID_INPUT,"Non-finite D3D9 transform or position");
      }
      return submit("legacy9DrawXYZ",[output.resource,snapshot,depthMode]);
    },
    legacy9DrawVertexBuffer(target,vertices,offset,first) {
      requireLive();
      const output=lookup(target),source=lookup(vertices,"vertexbuffer");
      requireValue(backend==="webgl2" && output.description.format==="rgba8unorm",UNSUPPORTED,"Legacy fixture needs WebGL2 RGBA8");
      legacy9VertexSpan(source.description.byteLength,offset,first);
      return submit("legacy9DrawVertexBuffer",[output.resource,source.resource,offset,first]);
    },
    legacy9DrawIndexed(target,vertices,indices,range) {
      requireLive();
      const output=lookup(target),source=lookup(vertices,"vertexbuffer"),elements=lookup(indices,"indexbuffer");
      requireValue(backend==="webgl2" && output.description.format==="rgba8unorm",UNSUPPORTED,"Legacy fixture needs WebGL2 RGBA8");
      const canonical={offset:range?.offset,base:range?.base,min:range?.min,count:range?.count,start:range?.start};
      legacy9IndexSpan(source.description.byteLength,elements.description.byteLength,canonical,elements.description.indexWidth);
      return submit("legacy9DrawIndexed",[output.resource,source.resource,elements.resource,canonical]);
    },
    legacy9DrawIndexedStrip(target,vertices,indices,range) {
      requireLive();
      const output=lookup(target),source=lookup(vertices,"vertexbuffer"),elements=lookup(indices,"indexbuffer");
      requireValue(backend==="webgl2" && output.description.format==="rgba8unorm",UNSUPPORTED,"Legacy fixture needs WebGL2 RGBA8");
      const canonical={offset:range?.offset,base:range?.base,min:range?.min,count:range?.count,start:range?.start,
        primitives:range?.primitives};
      legacy9StripSpan(source.description.byteLength,elements.description.byteLength,canonical,elements.description.indexWidth);
      return submit("legacy9DrawIndexedStrip",[output.resource,source.resource,elements.resource,canonical]);
    },
    drawFixtureTriangles(target,vertices,offset,first,count,pipeline,state) {
      requireLive();
      const volume=state?.volumeTarget;
      const output=lookup(target,volume===undefined ? "texture2d" : "texture3d");
      requireValue(output.description.renderTarget===true,UNSUPPORTED,"Fixture needs a render target");
      let {width,height}=output.description;
      if (volume!==undefined) {
        requireValue(validVolumeTarget(output.description.depth,output.description.mipLevelCount,volume),
          INVALID_INPUT,"Invalid volume render target view");
        width=Math.max(1,width>>>volume.mipLevel);
        height=Math.max(1,height>>>volume.mipLevel);
      }
      const inline=state?.index?.inline===true;
      const inlineVertices=state?.inlineVertices===true;
      if (inlineVertices) requireValue(backend==="webgpu" && renderer.createGeometryBuffer &&
        !state.index && !state.generated && vertices instanceof Uint8Array &&
        !(vertices.byteOffset%4) && !(vertices.byteLength%4) && uint(vertices.byteLength,4,65536),
        INVALID_INPUT,"Invalid inline vertex data");
      if (inline) {
        const {width,offset:start}=state.index;
        requireValue(backend==="webgpu" && renderer.createGeometryBuffer && !state.streams &&
          !offset && !first && vertices instanceof Uint8Array && !(vertices.byteOffset%4) &&
          vertices.byteLength<=65536 && uint(start,4,vertices.byteLength) && !(start%4) &&
          (width===2 || width===4) && uint(count,1,65536/width) &&
          Math.ceil((start+count*width)/16)*16===vertices.byteLength,
          INVALID_INPUT,"Invalid inline geometry");
      }
      const generated=state?.generated===true;
      if (generated) requireValue(backend==="webgpu" && vertices===null && !offset && !state.index &&
        !state.streams && !state.stride && uint(first,0,maxWord) && validD3D11Count(count,state.topology),
        INVALID_INPUT,"Invalid generated vertex draw");
      const buffer=generated ? null : inlineVertices ? {description:{byteLength:vertices.byteLength},resource:vertices} :
        inline ? {description:{byteLength:state.index.offset},resource:vertices} :
        lookup(vertices,"vertexbuffer");
      let capacity=Infinity;
      const instances=state?.instances ?? {count:1,first:0};
      requireValue(uint(instances.first,0,maxWord) && uint(instances.count,1,maxWord),
        INVALID_INPUT,"Invalid D3D11 instance range");
      const instanceSpan=(bytes,offset,stride)=>{
        requireValue(uint(offset,0,bytes-4) && !(offset%4) && uint(stride,0,2048) && !(stride%4) &&
          (!stride || instances.first+instances.count<=Math.floor((bytes-offset)/stride)),
          INVALID_INPUT,"Instance range exceeds a bound stream");
      };
      if (state?.instanceFirst) instanceSpan(buffer.description.byteLength,offset,state.stride);
      if (state?.streams) {
        requireValue(backend==="webgpu" && Array.isArray(state.streams) && state.streams.length<=15,
          INVALID_INPUT,"Invalid D3D11 stream count");
        const streams=state.streams.map(({handle,offset,stride,instance})=>{
          if (inlineVertices) requireValue(handle===vertices,INVALID_INPUT,"Inline streams must share the same span");
          const stream=inlineVertices ? buffer : lookup(handle,"vertexbuffer"), bytes=stream.description.byteLength;
          requireValue(uint(offset,0,bytes-4) && offset%4===0 && uint(stride,0,2048) && stride%4===0,
            INVALID_INPUT,"Invalid D3D11 stream range");
          if (instance) instanceSpan(bytes,offset,stride);
          else if (stride) capacity=Math.min(capacity,Math.floor((bytes-offset)/stride));
          return {buffer:stream.resource,offset,stride};
        });
        state={...state,streams};
      }
      if (state?.index) {
        const indices=inline ? undefined : lookup(state.index.handle,"indexbuffer");
        const data=inline ? vertices : indices.description.indexData;
        requireValue(backend==="webgpu" && data,INVALID_INPUT,"Missing D3D11 indices");
        indexedRange(buffer.description.byteLength,offset,state.stride,data,state.index,first,count,capacity,state.topology,state.instanceFirst);
        if (!inline) state={...state,index:{...state.index,buffer:indices.resource}};
      } else if (!generated) {
        if (!state?.instanceFirst) fixtureTriangleRange(buffer.description.byteLength,offset,first,count,state?.stride,state?.topology);
        else requireValue(uint(first,0,maxWord) && validD3D11Count(count,state.topology),INVALID_INPUT,"Invalid D3D11 vertex range");
        requireValue(first+count<=capacity,INVALID_INPUT,"Vertex range exceeds a bound stream");
      }
      if (state?.images) {
        requireValue(Array.isArray(state.images) && state.images.length<=16,INVALID_INPUT,"Invalid texture bindings");
        const images=state.images.map(handle=>{
          if (handle===null) return null;
          const source=lookup(handle,handle?.type==="texture3d" ? "texture3d" : "texture2d");
          requireValue(source!==output,INVALID_INPUT,"Cannot sample the current target");
          return source.resource;
        });
        state={...state,images};
      }
      if (state?.viewport!==undefined)
        requireValue(validD3D11Viewport(state.viewport),INVALID_INPUT,"Invalid D3D11 viewport");
      if (state?.scissor) {
        const {left,top,right,bottom}=state.scissor;
        requireValue(uint(left,0,width-1) && uint(right,left+1,width) &&
          uint(top,0,height-1) && uint(bottom,top+1,height),
          INVALID_INPUT,"Invalid D3D11 scissor rectangle");
      }
      const args=[output.resource,buffer?.resource ?? null,offset,first,count,pipeline];
      if (state) args.push(state);
      return submit("drawFixtureTriangles",args);
    },
    ...(renderer.videoBlt ? {
      videoBlt(handle,video) {
        requireLive();
        const {resource,description}=lookup(handle);
        const {frame,rects,background}=video;
        requireValue(description.renderTarget && description.format==="bgra8unorm" &&
          (description.sampleCount??1)===1 && frame && rects?.length===12 && rects.every(Number.isInteger) &&
          background?.length===4 && background.every(Number.isFinite),INVALID_INPUT,"Invalid video processor target");
        const [x,y,r,b,dx,dy,dr,db]=rects;
        requireValue(x>=0 && y>=0 && r>x && b>y && r<=frame.displayWidth && b<=frame.displayHeight &&
          dr>dx && db>dy,INVALID_INPUT,"Invalid video processor rectangles");
        return submit("videoBlt",[resource,video]);
      },
    } : {}),
    ...(renderer.paint2D ? {
      paint2D(handle,bytes,bitmap,source) {
        requireLive();
        const target=lookup(handle);
        const image=source===undefined ? undefined : lookup(source);
        if (image) requireValue(bitmap && target!==image && image.description.renderTarget===true &&
          image.description.format==="bgra8unorm",INVALID_INPUT,"Direct2D requires a distinct BGRA source");
        requireValue(target.description.renderTarget===true && target.description.format==="bgra8unorm",
          INVALID_INPUT,"Direct2D requires a BGRA target");
        return submit("paint2D",[target.resource,bytes,bitmap,image?.resource]);
      },
    } : {}),
    generateVolumeMips(handle, view) {
      requireLive();
      const {resource,description}=lookup(handle,"texture3d");
      requireValue(description.renderTarget && renderer.generateVolumeMips,UNSUPPORTED,
        "Mip generation needs a renderable volume");
      requireValue(validMipRange(description.mipLevelCount,view),INVALID_INPUT,"Invalid mip generation range");
      const {baseMipLevel,mipLevelCount}=view;
      return submit("generateVolumeMips",[resource,{baseMipLevel,mipLevelCount}]);
    },
    clearTexture3D(handle, color, view) {
      requireLive();
      const {resource,description}=lookup(handle,"texture3d");
      requireValue(description.renderTarget===true,UNSUPPORTED,"Texture is not a volume render target");
      requireValue(validVolumeTarget(description.depth,description.mipLevelCount,view),
        INVALID_INPUT,"Invalid volume render target view");
      requireValue(Array.isArray(color) && color.length===4,INVALID_INPUT,"An RGBA color is required");
      const components=Array.from(color);
      requireValue(components.every(Number.isFinite),INVALID_INPUT,"Invalid volume clear color");
      const {firstSlice,sliceCount,mipLevel}=view;
      return submit("clearTexture3D",[resource,components,{firstSlice,sliceCount,mipLevel}]);
    },
    clearTexture2D(handle, color) {
      requireLive();
      const {resource,description}=lookup(handle);
      requireValue(description.renderTarget===true,UNSUPPORTED,"Texture is not a render target");
      requireValue(Array.isArray(color) && color.length===4,INVALID_INPUT,"An RGBA color is required");
      const components=Array.from(color);
      requireValue(components.every(value=>Number.isFinite(value) && value>=0 && value<=1),
        INVALID_INPUT,"Clear color must have four finite normalized components");
      return submit("clearTexture2D",[resource,components]);
    },
    copyTexture2D(source, destination, rect, origin) {
      requireLive();
      const src = uncompressed(source), dst = uncompressed(destination);
      const region = asRectangle(rect, src.description.width, src.description.height);
      const offset = asOrigin(origin, dst.description.width, dst.description.height, region);
      requireValue(src !== dst, UNSUPPORTED, "Same-texture copies are not supported");
      requireValue(src.description.format === dst.description.format, UNSUPPORTED, "Texture copy requires the same format");
      return submit("copyTexture2D", [src.resource,dst.resource,region,offset]);
    },
    presentTexture2D(handle) {
      requireLive();
      const {resource,description} = uncompressed(handle);
      requireValue(presentTextureFormat === undefined || description.format === presentTextureFormat,
        UNSUPPORTED, "Texture format cannot present on this backend surface");
      return submit("presentTexture2D", [resource]);
    },
    async readTexture2D(handle, rect) {
      requireLive();
      const {resource,description} = uncompressed(handle);
      const region = asRectangle(rect, description.width, description.height);
      const {rowBytes}=textureRows(description.format,region.width,region.height);
      const bytes = byteLength(rowBytes,region.height,rowBytes);
      const data = await invokeAsync("readTexture2D", [resource,region]);
      requireLive();
      requireValue(data instanceof Uint8Array && data.byteLength === bytes, BACKEND_FAILURE,
        "Graphics backend returned an invalid readback buffer");
      // The bytes only prove this read; serial completion needs a fence.
      return data;
    },
    ...(renderer.freezeCompositionTexture ? {
      freezeCompositionTexture(handle) {
        requireLive();
        return renderer.freezeCompositionTexture(uncompressed(handle).resource);
      },
    } : {}),
    async snapshotTexture2D(handle,producerSerial,alphaMode) {
      requireLive();
      const {resource,description}=uncompressed(handle);
      requireValue(uint(producerSerial,1,submitted),INVALID_INPUT,"Texture producer serial was not submitted");
      const throughSerial=submitted; // Later submissions must not redefine this snapshot.
      const isBitmap=value=>typeof ImageBitmap==="function" && value instanceof ImageBitmap;
      const discard=value=>{ if (isBitmap(value)) value.close(); };
      requireValue(alphaMode===undefined || alphaMode==="opaque",INVALID_INPUT,"Unknown snapshot alpha mode");
      requireValue(alphaMode===undefined || renderer.opaqueTextureSnapshots===true,
        UNSUPPORTED,"Opaque texture snapshots are unavailable");
      const bitmap=await invokeAsync("snapshotTexture2D",
        alphaMode===undefined ? [resource] : [resource,alphaMode],discard);
      if (lost || !isBitmap(bitmap) || bitmap.width!==description.width || bitmap.height!==description.height) {
        discard(bitmap);
        if (lost) throw lost;
        throw new GraphicsError(BACKEND_FAILURE,"Invalid browser texture snapshot");
      }
      // A snapshot normally only owns an image. The legacy WebGL path
      // also waits for an explicit GPU fence before returning that image.
      // A late fence or a concurrently submitted draw must not change
      // which commands this particular fence covers.
      if (renderer.fencedTextureSnapshots===true)
        completed=Math.max(completed,throughSerial);
      return {bitmap,throughSerial};
    },
    waitForSerial,
    dispose() {
      if (disposed) return;
      disposed = true;
      const resources = Array.from(live.values());
      lose(new GraphicsError(DEVICE_LOST, "Graphics device was disposed"));
      // Device-owned adapters dispose all resources themselves; otherwise
      // release each tracked allocation, without reopening the device.
      if (renderer.dispose) invokeSync("dispose", []);
      else {
        let firstError;
        for (const record of resources) {
          try { invokeSync(record.type==="texture2d" || record.type==="texture3d" ? "destroyTexture" :
              record.type==="indexbuffer" ? "destroyIndexBuffer" : "destroyVertexBuffer",
            [record.resource]); }
          catch (error) { firstError ??= error; }
        }
        if (firstError) throw firstError;
      }
    },
  });
}
