// Private async client for the dedicated renderer worker. Each upload owns
// a bounded, detached-on-send staging allocation, never the caller's buffer.
import {GraphicsError, GraphicsErrorCode as E} from "./contract.js";

import {RENDERER_PROTOCOL_VERSION as VERSION} from "./renderer-protocol.js";
const canceled = () => new GraphicsError("canceled","Graphics device creation was canceled");
const invalid = message => new GraphicsError(E.INVALID_INPUT,message);
const lost = message => new GraphicsError(E.DEVICE_LOST,message);
const remoteError = value => new GraphicsError(value?.code ?? E.BACKEND_FAILURE,
  value?.message ?? "Renderer command failed");

export async function connectGraphicsRenderer(port) {
  let nextId=0, closed=false, active=null, creating=false;
  const pending = new Map();
  function request(op, fields={}, transfer=[]) {
    if (closed) throw lost("Graphics worker is closed");
    if (nextId===Number.MAX_SAFE_INTEGER) throw new GraphicsError(E.BACKEND_FAILURE,"Graphics request IDs exhausted");
    const id=++nextId;
    const result = new Promise((resolve,reject) => pending.set(id,{resolve,reject}));
    try { port.postMessage({version:VERSION,id,op,...fields},transfer); }
    catch (error) {
      pending.get(id).reject(error);
      pending.delete(id);
    }
    return {id,result};
  }
  function onMessage({data}) {
    if (!data || data.version!==VERSION) {
      close(remoteError({code:"incompatible-version",message:"Unsupported graphics transport version"}));
      return;
    }
    if (data.type==="response") {
      const command=pending.get(data.id);
      if (!command) {
        data.result?.bitmap?.close?.();
        return;
      }
      pending.delete(data.id);
      if (data.ok) command.resolve(data.result);
      else command.reject(remoteError(data.error));
    } else if (data.type==="device-lost") {
      if (active?.token===data.device) retire(active,remoteError(data.error));
    } else if (data.type==="protocol-error") {
      close(remoteError(data.error));
    }
  }
  function onError() { close(lost("Graphics worker failed")); }
  function retire(session,error) {
    if (active===session) active=null;
    session.error ??= error;
    session.resolveLost(session.error);
  }
  function close(error=lost("Graphics worker is closed")) {
    if (closed) return;
    closed=true;
    port.removeEventListener("message",onMessage);
    for (const event of ["error","messageerror","close"]) port.removeEventListener(event,onError);
    if (active) retire(active,error);
    for (const pair of pending.values()) pair.reject(error);
    pending.clear();
    if (typeof port.terminate==="function") port.terminate();
    else port.close?.();
  }
  port.addEventListener("message",onMessage);
  for (const event of ["error","messageerror","close"]) port.addEventListener(event,onError);
  port.start?.();
  let limits;
  try {
    const hello=await request("hello").result;
    if (hello?.version!==VERSION || !Number.isSafeInteger(hello?.limits?.MAX_TRANSFER_BYTES)) {
      throw remoteError({code:"incompatible-version",message:"Invalid graphics worker capabilities"});
    }
    limits=Object.freeze(hello.limits);
  } catch (error) {
    close();
    throw error;
  }

  async function createDevice({backend,canvas,canvasFormat,signal}={}) {
    if (creating || active) throw new GraphicsError("busy","Graphics worker already owns or is opening a device");
    if (signal?.aborted) throw canceled();
    creating=true;
    try {
      const {id,result}=request("createDevice",{backend,canvas,canvasFormat},canvas ? [canvas] : []);
      function cancel() { try { void request("cancelDevice",{target:id}).result.catch(()=>{}); } catch {} }
      signal?.addEventListener("abort",cancel,{once:true});
      let description;
      try { description=await result; }
      finally { signal?.removeEventListener("abort",cancel); }
      if (signal?.aborted) {
        await request("disposeDevice",{device:description.device}).result.catch(()=>{});
        throw canceled();
      }
      if (closed) throw lost("Graphics worker is closed");
      const session={token:description.device,error:null};
      const deviceLost = new Promise(resolve=>{ session.resolveLost=resolve; });
      function send(op,fields,transfer) {
        if (session.error) return Promise.reject(session.error);
        return request(op,{device:session.token,...fields},transfer).result;
      }
      active=session;
      return Object.freeze({
        ...description,
        textureFormats:Object.freeze(description.textureFormats),
        ...(description.renderTargetFormats ? {renderTargetFormats:Object.freeze(description.renderTargetFormats)} : {}),
        lost:deviceLost,
        createTexture2D: async desc => (await send("createTexture2D",{desc})).handle,
        destroyTexture: async handle => (await send("destroyTexture",{handle})).submittedSerial,
        copyTexture2D: async (source,destination,sourceRegion,destinationOrigin) =>
          (await send("copyTexture2D",{source,destination,sourceRegion,destinationOrigin})).submittedSerial,
        uploadTexture2D: async (handle,region,upload) => {
          const rowBytes=region?.width*4, pitch=upload?.bytesPerRow;
          const length=(region?.height-1)*pitch+rowBytes;
          if (!Number.isSafeInteger(rowBytes) || rowBytes<=0 ||
              !Number.isSafeInteger(region?.height) || region.height<=0 ||
              !Number.isSafeInteger(pitch) || pitch<rowBytes || !Number.isSafeInteger(length) ||
              length>limits.MAX_TRANSFER_BYTES || !(upload.data instanceof Uint8Array) || upload.data.byteLength<length) {
            throw invalid("Texture upload exceeds the staging span or has an invalid pitch");
          }
          // Uint8Array construction copies even a SharedArrayBuffer-backed
          // range; the producer remains responsible for byte publication.
          const data=new Uint8Array(upload.data.subarray(0,length));
          return (await send("uploadTexture2D",{handle,region,upload:{bytesPerRow:pitch,data}},[data.buffer])).submittedSerial;
        },
        presentTexture2D: async handle => (await send("presentTexture2D",{handle})).submittedSerial,
        readTexture2D: async (handle,region) => (await send("readTexture2D",{handle,region})).data,
        ...(description.textureClears===true ? {clearTexture2D:async (handle,color)=>
          (await send("clearTexture2D",{handle,color})).submittedSerial} : {}),
        ...(description.immutableVertexBuffers===true || description.legacy9VertexBuffers===true ? {
          createImmutableVertexBuffer:async bytes=>{
            if (!(bytes instanceof Uint8Array) || !bytes.byteLength || bytes.byteLength%4 ||
                bytes.byteLength>Math.min(65536,limits.MAX_TRANSFER_BYTES))
              throw invalid("Invalid immutable vertex-buffer staging size");
            const copy=new Uint8Array(bytes);
            return (await send("createImmutableVertexBuffer",{bytes:copy},[copy.buffer])).handle;
          },
          destroyVertexBuffer:async handle=>(await send("destroyVertexBuffer",{handle})).submittedSerial,
          ...(description.immutableVertexBuffers===true ? {probeVertexBuffer:async handle=>send("probeVertexBuffer",{handle})} : {}),
        } : {}),
        ...(description.legacy9===true ? {
          legacy9Clear:async (target,color)=>(await send("legacy9Clear",{target,color})).submittedSerial,
          legacy9Draw:async (target,bytes)=>{
            if (!(bytes instanceof Uint8Array) || bytes.byteLength!==60) throw invalid("Invalid legacy FVF staging");
            const copy=new Uint8Array(bytes);
            return (await send("legacy9Draw",{target,bytes:copy},[copy.buffer])).submittedSerial;
          },
        } : {}),
        ...(description.legacy9===true && description.legacy9Scissor===true ? {
          legacy9Scissor:async (target,state)=>(await send("legacy9Scissor",{target,state})).submittedSerial,
        } : {}),
        ...(description.legacy9===true && description.legacy9ColorWrite===true ? {
          legacy9ColorWrite:async (target,mode,mask)=>(await send("legacy9ColorWrite",{target,mode,mask})).submittedSerial,
        } : {}),
        ...(description.legacy9===true && description.legacy9Viewport===true ? {
          legacy9Viewport:async (target,state)=>(await send("legacy9Viewport",{target,state})).submittedSerial,
        } : {}),
        ...(description.legacy9VertexBuffers===true ? {
          legacy9DrawVertexBuffer:async (target,vertices,offset,first)=>
            (await send("legacy9DrawVertexBuffer",{target,vertices,offset,first})).submittedSerial,
        } : {}),
        ...(description.legacy9IndexBuffers===true ? {
          createImmutableIndexBuffer:async bytes=>{
            if (!(bytes instanceof Uint8Array) || bytes.byteLength<6 || bytes.byteLength%2 ||
                bytes.byteLength>Math.min(65536,limits.MAX_TRANSFER_BYTES))
              throw invalid("Invalid immutable INDEX16 staging size");
            const copy=new Uint8Array(bytes);
            return (await send("createImmutableIndexBuffer",{bytes:copy},[copy.buffer])).handle;
          },
          destroyIndexBuffer:async handle=>(await send("destroyIndexBuffer",{handle})).submittedSerial,
          legacy9DrawIndexed:async (target,vertices,indices,range)=>
            (await send("legacy9DrawIndexed",{target,vertices,indices,range})).submittedSerial,
        } : {}),
        ...(description.legacy9IndexBuffers===true && description.legacy9Index32===true ? {
          createImmutableIndexBuffer32:async bytes=>{
            if (!(bytes instanceof Uint8Array) || bytes.byteLength<12 || bytes.byteLength%4 ||
                bytes.byteLength>Math.min(65536,limits.MAX_TRANSFER_BYTES))
              throw invalid("Invalid immutable INDEX32 staging size");
            const copy=new Uint8Array(bytes);
            return (await send("createImmutableIndexBuffer32",{bytes:copy},[copy.buffer])).handle;
          },
        } : {}),
        ...(description.legacy9IndexBuffers===true && description.legacy9IndexStrip===true ? {
          legacy9DrawIndexedStrip:async (target,vertices,indices,range)=>
            (await send("legacy9DrawIndexedStrip",{target,vertices,indices,range})).submittedSerial,
        } : {}),
        ...(description.fixtureTriangle===true ? {
          drawFixtureTriangles:async (target,vertices,offset,first,count,vertex,pixel,layout)=>
            (await send("drawFixtureTriangles",{target,vertices,offset,first,count,vertex,pixel,layout})).submittedSerial,
        } : {}),
        snapshotTexture2D: async (handle,producerSerial,alphaMode) => send("snapshotTexture2D",
          {handle,producerSerial,...(alphaMode===undefined ? {} : {alphaMode})}),
        waitForSerial: async serial => (await send("waitForSerial",{serial})).completedSerial,
        async dispose() {
          if (session.error) return;
          session.disposePromise ??= send("disposeDevice").finally(
            ()=>retire(session,lost("Graphics device was disposed")));
          await session.disposePromise;
        },
      });
    } finally { creating=false; }
  }

  return Object.freeze({limits,createDevice,close:()=>close()});
}
