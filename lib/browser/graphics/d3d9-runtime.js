import { createGraphicsDevice, dxtFamily } from "./contract.js";
import { createWebGL2Renderer, legacyContext } from "./webgl2-textures.js";
import { anisotropySupport, createFixedPipeline, nativeDxt } from "./webgl2-fixed.js";
import { wineDxtDecoder } from "./dxt.js";

const unavailable = 0xc00000bb, invalid = 0xc000000d, lost = 0xc0000008;

// One renderer per process group. The broker checks the owning window and
// thread before dispatching, and rechecks the window when publishing a frame.
export function createD3D9Runtime(loadDxt, firstToken = 1) {
  let dxt, canvas, maxAnisotropy;
  // D3D9 may ask about filtering before CreateDevice. Use that same
  // context for the first swap chain, including on headless adapters.
  function textureFilterLimit() {
    if (maxAnisotropy===undefined) {
      canvas??=new OffscreenCanvas(1,1);
      maxAnisotropy=anisotropySupport(legacyContext(canvas)).max;
    }
    return maxAnisotropy;
  }
  let device, target, index32, token = firstToken - 1, serial = 0;
  const vertices = new Map(), indices = new Map();
  let spare=[], cursor=0, discardDepth=false;
  let eventGoal=0, waiting=false, eventError=0;
  async function signalEvents(current) {
    waiting=true;
    try {
      while (device===current && current.completedSerial<eventGoal)
        await current.waitForSerial(eventGoal);
    } catch (error) {
      if (device===current) eventError=error.code==="device-lost" ? lost : unavailable;
    } finally {
      if (device===current) waiting=false;
    }
  }
  function createChain(width,height,options) {
    const buffers=[];
    try {
      for (let i=0;i<=(options&3);++i) buffers.push(device.createTexture2D({
        width,height,format:"rgba8unorm",legacy9Alpha:!!(options&8),
      }));
      return buffers;
    } catch (error) {
      for (const buffer of buffers) device.destroyTexture(buffer);
      throw error;
    }
  }
  function bindChain(buffers,options) {
    [target,...spare]=buffers;
    cursor=0;
    discardDepth=!!(options&4);
    serial=0;
  }
  function dispose() {
    device?.dispose();
    eventGoal=eventError=0;
    waiting=false;
    device = target = dxt = canvas = maxAnisotropy = undefined;
    spare=[];
    vertices.clear();
    indices.clear();
  }
  async function transfer(q) {
    try {
      const {command, width, height, resource} = q;
      if (q.kind === "graphicsTestD3D9ColorWrite") {
        if (!device || resource !== token) return lost;
        device.legacy9ColorWrite(target, q.mode, q.mask);
        return 0;
      }
      if (!q.legacy9) return unavailable;
      if (command === 1) {
        if (device) return invalid;
        try {
          if (!canvas) canvas=new OffscreenCanvas(width,height);
          else { canvas.width=width; canvas.height=height; }
          const renderer = createWebGL2Renderer(canvas, {
            batchFixedDraws:true, createFixedPipeline:(gl,check)=>createFixedPipeline(gl,check,dxt), d3d9Fixture:true, d3d9Index32Fixture:true, d3d9IndexStripFixture:true,
            d3d9ScissorFixture:true, d3d9ViewportFixture:true, d3d9ColorWriteFixture:true,
          });
          dxt={extension:canvas.getContext("webgl2").getExtension("WEBGL_compressed_texture_s3tc")};
          index32 = !!renderer.createImmutableIndexBuffer32;
          device = createGraphicsDevice(renderer);
          bindChain(createChain(width,height,q.color),q.color);
          return ++token;
        } catch {
          dispose();
          return unavailable;
        }
      }
      if (!device || resource !== token) return lost;
      if (command === 6) { dispose(); return 0; }
      if (device.isLost) return lost;
      switch (command) {
        case 2: serial = device.legacy9Clear(target, q.color); break;
        case 18:
          serial = device.legacy9Clear(target, q.color, {
            flags: width & 7, depth: height / 0xffffff, stencil: width >>> 8,
          });
          break;
        case 3: serial = device.legacy9Draw(target, q.bytes); break;
        case 20:
          serial=device.legacy9Blend(target,!!width,height&15,(height>>>4)&15,height>>>8);
          break;
        case 19: serial = device.legacy9DrawXYZ(target, q.bytes, height); break;
        case 21: case 22: case 23: case 24: case 25:
          if (command===21 && dxtFamily(height) && !nativeDxt(dxt,q.color) && !dxt.decode) {
            if (!loadDxt) return unavailable;
            const current=device, decoder=wineDxtDecoder(await loadDxt());
            if (device!==current) return lost;
            dxt.decode=decoder;
          }
          serial=device.legacy9Fixed(target,command,width,height,q.color,q.bytes);
          break;
        case 27: {
          if (eventError) return eventError;
          // Zero issues an event. Nonzero polls a previously issued serial.
          // waitForIdle inserts and flushes the WebGL fence at issue time.
          if (width) return width>eventGoal ? invalid : Number(width>device.completedSerial);
          const through=device.submittedSerial;
          if (through>0x7fffffff) return unavailable;
          if (through<=device.completedSerial) return 0;
          eventGoal=through;
          if (!waiting) void signalEvents(device);
          return through;
        }
        case 26: {
          const rgba=await device.legacy9Readback(target,q.color & 0x7fffffff,width,height);
          // The render target is stored top down. D3D9 locks expose little-endian
          // A8R8G8B8 or opaque X8R8G8B8, while WebGL returns RGBA bytes.
          const src=new Uint32Array(rgba.buffer,rgba.byteOffset,width*height);
          const dst=new Uint32Array(q.buffer);
          const opaque=q.color>>>31 ? 0xff000000 : 0;
          for (let i=0;i<src.length;++i) {
            const p=src[i];
            dst[i]=(p&0xff00ff00)|((p&255)<<16)|((p>>>16)&255)|opaque;
          }
          return 0;
        }
        case 4: {
          const {bitmap} = await device.snapshotTexture2D(target, serial);
          try {
            if (!await q.publishLegacy9(bitmap)) return invalid;
            if (!device) return lost;
            if (spare.length || discardDepth) {
              serial=device.legacy9Flip(target,spare[cursor]??target,discardDepth);
              if (spare.length) cursor=(cursor+1)%spare.length;
            }
            return 0;
          }
          finally { bitmap.close(); }
        }
        case 5: return 0;
        case 7: {
          const next=createChain(width,height,q.color);
          let committed=false;
          try { committed=await q.commitLegacy9Reset(token + 1); }
          finally {
            if (!committed) for (const buffer of next) device?.destroyTexture(buffer);
          }
          if (!device) return lost;
          if (!committed) return invalid;
          device.destroyTexture(target);
          for (const buffer of spare) device.destroyTexture(buffer);
          for (const buffer of vertices.values()) device.destroyVertexBuffer(buffer);
          for (const buffer of indices.values()) device.destroyIndexBuffer(buffer);
          vertices.clear();
          indices.clear();
          bindChain(next,q.color);
          return ++token;
        }
        case 8: case 11: case 14: {
          if (command === 14 && !width) return index32 ? 0 : unavailable;
          const vertex = command === 8, buffers = vertex ? vertices : indices;
          const id = vertex ? q.vertexToken : q.indexToken;
          const create = vertex ? device.createImmutableVertexBuffer :
            command === 14 ? device.createImmutableIndexBuffer32 : device.createImmutableIndexBuffer;
          const destroy = vertex ? device.destroyVertexBuffer : device.destroyIndexBuffer;
          if (!create) return unavailable;
          const previous = buffers.get(height);
          if (height && !previous) return lost;
          const buffer = create(q.bytes);
          if (!q.commitLegacy9BufferUpload()) { destroy(buffer); return lost; }
          buffers.set(id, buffer);
          if (previous) destroy(previous);
          return id;
        }
        case 9: serial = device.legacy9DrawVertexBuffer(target, vertices.get(width), height, q.color); break;
        case 10: device.destroyVertexBuffer(vertices.get(width)); vertices.delete(width); break;
        case 13: device.destroyIndexBuffer(indices.get(width)); indices.delete(width); break;
        case 12: case 15: {
          if (command === 15 && !width) return 0;
          const draw = command === 12 ? device.legacy9DrawIndexed : device.legacy9DrawIndexedStrip;
          serial = draw(target, vertices.get(width), indices.get(height), q.range);
          break;
        }
        case 16: if (width) serial = device.legacy9Scissor(target, q.scissor); break;
        case 17: if (width) serial = device.legacy9Viewport(target, q.viewport); break;
        default: return unavailable;
      }
      return 0;
    } catch (error) {
      if (error.code === "invalid-input") return invalid;
      if (error.code === "device-lost" || error.code === "invalid-resource") return lost;
      return unavailable;
    }
  }
  return {transfer, dispose, textureFilterLimit};
}
