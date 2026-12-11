// Internal Worker/MessagePort transport. One instance owns one active device.
// Requests: {version,id,op,...}; strictly increasing per-client ids. Replies:
// {version,type:"response",id,ok,result|error}. No guest addresses or backend
// handles cross this boundary. The caller must transfer staging bytes from an
// independently owned buffer, not forward the guest heap.
import {createGraphicsDevice, fixtureTriangleRange, GraphicsError, GraphicsErrorCode as E} from "./contract.js";
import {RENDERER_PROTOCOL_VERSION as VERSION} from "./renderer-protocol.js";

const PROTOCOL = Object.freeze({
  MAX_TRANSFER_BYTES: 16*1024*1024,
  MAX_RESIDENT_TEXTURE_BYTES: 256*1024*1024,
  MAX_TEXTURES: 512,
  MAX_ASYNC_REQUESTS: 16,
});
const CANCELED = "canceled", BUSY = "busy", VERSION_MISMATCH = "incompatible-version";
const errors = new Set([...Object.values(E),CANCELED,BUSY,VERSION_MISMATCH]);
const fault = (code,message) => new GraphicsError(code,message);
const check = (ok,code,message) => { if (!ok) throw fault(code,message); };
const isRecord = value => value != null && typeof value === "object" && !Array.isArray(value);
const id = value => Number.isSafeInteger(value) && value>0;
const validToken = value => typeof value === "string" && value.length>0 && value.length<=128;
const serializeError = error => error instanceof GraphicsError && errors.has(error.code) ?
  {code:error.code,message:error.message.slice(0,240)} :
  {code:E.BACKEND_FAILURE,message:"Graphics backend operation failed"};

function byteCount(desc, limit, message) {
  check(desc != null && id(desc.width) && id(desc.height), E.INVALID_INPUT, "Invalid texture extent");
  check(desc.width<=Math.floor(limit/4/desc.height), E.INVALID_INPUT, message);
  return desc.width*desc.height*4;
}
function checkedLimits(values={}) {
  const limits={...PROTOCOL,...values};
  for (const key of Object.keys(limits))
    check(PROTOCOL[key] !== undefined && id(limits[key]) && limits[key]<=PROTOCOL[key],
      E.INVALID_INPUT,"Invalid renderer transport limit");
  return Object.freeze(limits);
}

export function attachGraphicsWorkerEndpoint(port, {
  createBackend,
  generateToken=()=>globalThis.crypto.randomUUID(),
  didCreateDevice,
  prepareFixtureTriangle,
  limits,
} = {}) {
  check(typeof createBackend==="function",E.INVALID_INPUT,"A graphics backend factory is required");
  limits=checkedLimits(limits);
  let negotiated=false, closed=false, lastId=0, generation=0, opening=null, active=null, retired=null;
  const send=(packet, transfer=[])=>{ if (!closed) port.postMessage({version:VERSION,...packet},transfer); };
  const reply=(id,result,transfer)=>send({type:"response",id,ok:true,result},transfer);
  const fail=(id,reason)=>send({type:"response",id,ok:false,error:serializeError(reason)});
  const releaseUnowned=renderer=>{ try { renderer?.dispose?.(); } catch { /* late or failed creation */ } };

  function retire(session, reason, notify) {
    if (active!==session) return;
    active=null;
    retired=session.token;
    // Respond now even if the native backend never resolves a pending read or fence.
    for (const req of session.pending) fail(req,reason);
    session.pending.clear();
    session.resources.clear();
    let failure;
    try { session.device.dispose(); }
    catch (error) { failure=error; }
    if (notify) send({type:"device-lost",device:session.token,error:serializeError(reason)});
    return failure;
  }

  function noticeLoss(session, reason) {
    retire(session,fault(E.DEVICE_LOST,reason?.message || "Graphics device was lost"),true);
  }

  function handleLossAfterFailure(session, reason) {
    if (session?.device.isLost) noticeLoss(session,reason);
  }

  async function create(task, options) {
    let backend;
    try {
      backend=await createBackend({...options,signal:task.abort.signal});
      // Some native factories cannot abort while waiting for the GPU.
      if (closed || opening!==task) {
        releaseUnowned(backend);
        return;
      }
      check(backend?.backend===options.backend,E.BACKEND_FAILURE,"Backend does not match requested API family");
      const entropy=generateToken();
      check(validToken(entropy) && entropy.length<104 && generation<Number.MAX_SAFE_INTEGER,
        E.BACKEND_FAILURE,"Could not issue a graphics device identity");
      const token=`${entropy}:${++generation}`;
      const device=createGraphicsDevice(backend);
      const session={token,device,pending:new Set(),resources:new Map(),bytes:0,
        legacy9:device.backend==="webgl2" && typeof backend.legacy9Clear==="function" && typeof backend.legacy9Draw==="function",
        legacy9VertexBuffers:backend.backend==="webgl2" && typeof backend.legacy9DrawVertexBuffer==="function" &&
          typeof backend.createImmutableVertexBuffer==="function" && typeof backend.destroyVertexBuffer==="function",
        legacy9IndexBuffers:backend.backend==="webgl2" && typeof backend.legacy9DrawIndexed==="function" &&
          typeof backend.createImmutableIndexBuffer==="function" && typeof backend.destroyIndexBuffer==="function",
        legacy9IndexStrip:backend.backend==="webgl2" && typeof backend.legacy9DrawIndexedStrip==="function",
        legacy9ColorWrite:backend.backend==="webgl2" && typeof backend.legacy9ColorWrite==="function",
        legacy9Viewport:backend.backend==="webgl2" && typeof backend.legacy9Viewport==="function",
        legacy9Scissor:backend.backend==="webgl2" && typeof backend.legacy9Scissor==="function",
        legacy9Index32:backend.backend==="webgl2" && typeof backend.createImmutableIndexBuffer32==="function",
        fixtureTriangle:typeof prepareFixtureTriangle==="function" && typeof backend.drawFixtureTriangles==="function",
        vertexBuffers:typeof backend.createImmutableVertexBuffer==="function" &&
          typeof backend.destroyVertexBuffer==="function" && typeof backend.probeVertexBuffer==="function"};
      // Explicit fixture hook; normal renderer startup has no observer.
      didCreateDevice?.(backend,token);
      opening=null;
      active=session;
      if (backend.lost) Promise.resolve(backend.lost).then(
        reason=>noticeLoss(session,reason), reason=>noticeLoss(session,reason));
      reply(task.id,{device:token,backend:device.backend,maxTextureDimension2D:device.maxTextureDimension2D,
        textureFormats:device.textureFormats,presentTextureFormat:device.presentTextureFormat,
        adapterKind:backend.adapterKind==="software" ? "software" : "unspecified",
        textureSnapshots:typeof backend.snapshotTexture2D==="function",
        ...(device.renderTargetFormats.length ? {textureClears:true,renderTargetFormats:device.renderTargetFormats} : {}),
        ...(session.vertexBuffers ? {immutableVertexBuffers:true} : {}),
        ...(session.fixtureTriangle ? {fixtureTriangle:true} : {}),
        ...(session.legacy9 ? {legacy9:true} : {}),
        ...(session.legacy9 && session.legacy9Scissor ? {legacy9Scissor:true} : {}),
        ...(session.legacy9 && session.legacy9ColorWrite ? {legacy9ColorWrite:true} : {}),
        ...(session.legacy9 && session.legacy9Viewport ? {legacy9Viewport:true} : {}),
        ...(session.legacy9VertexBuffers ? {legacy9VertexBuffers:true} : {}),
        ...(session.legacy9IndexBuffers ? {legacy9IndexBuffers:true} : {}),
        ...(session.legacy9Index32 && session.legacy9IndexBuffers ? {legacy9Index32:true} : {}),
        ...(session.legacy9IndexStrip && session.legacy9IndexBuffers ? {legacy9IndexStrip:true} : {})});
    } catch (error) {
      releaseUnowned(backend);
      if (!closed && opening===task) {
        opening=null;
        fail(task.id,error);
      }
    }
  }

  function cancel(task) {
    opening=null;
    task.abort.abort();
    fail(task.id,fault(CANCELED,"Graphics device creation was canceled"));
  }

  function sessionFor(token) {
    check(validToken(token),E.INVALID_RESOURCE,"Graphics device identity is invalid");
    if (token===retired) throw fault(E.DEVICE_LOST,"Graphics device is no longer active");
    check(active?.token===token,E.INVALID_RESOURCE,"Graphics device belongs to a different session");
    return active;
  }

  function fromWire(session, handle, type="texture2d") {
    check(isRecord(handle) && handle.device===session.token && handle.type===type &&
      id(handle.slot) && id(handle.generation),E.INVALID_RESOURCE,
      "Texture handle belongs to a different graphics device or resource type");
    const record=session.resources.get(handle.slot);
    check(record?.generation===handle.generation && record.type===type,E.INVALID_RESOURCE,"Texture handle is stale or unknown");
    return {device:session.device.deviceId,slot:handle.slot,generation:handle.generation,type:handle.type};
  }

  async function runAsync(session, request, invoke, kind) {
    try {
      const output=await invoke();
      if (!session.pending.delete(request)) {
        if (kind==="snapshot") output.bitmap.close();
        return;
      }
      if (kind==="snapshot") {
        try { reply(request,{...output,device:session.token},[output.bitmap]); }
        catch (error) { output.bitmap.close(); fail(request,error); }
      } else if (kind==="read") {
        // Transferring a subview would otherwise transfer unrelated backing
        // bytes as well. Keep the fast path when the allocation is exact.
        const buffer=output.buffer;
        const data=(buffer instanceof ArrayBuffer && output.byteOffset===0 &&
          buffer.byteLength===output.byteLength) ? output : new Uint8Array(output);
        reply(request,{data},[data.buffer]);
      } else if (kind==="submission") reply(request,{submittedSerial:output});
      else reply(request,{completedSerial:session.device.completedSerial});
    } catch (error) {
      if (!session.pending.delete(request)) return;
      fail(request,error);
      handleLossAfterFailure(session,error);
    }
  }

  function beginAsync(session, req, fn, kind) {
    check(session.pending.size<limits.MAX_ASYNC_REQUESTS,BUSY,"Too many graphics requests are waiting for the GPU");
    session.pending.add(req);
    void runAsync(session,req,fn,kind);
  }

  function onMessage({data}) {
    if (closed) return;
    if (!isRecord(data) || !id(data.id) || data.id<=lastId) {
      // Never claim a duplicate id as a second response to an in-flight request.
      send({type:"protocol-error",error:serializeError(fault(E.INVALID_INPUT,"Invalid or out-of-order graphics request id"))});
      return;
    }
    lastId=data.id;
    let session;
    try {
      check(data.version===VERSION,VERSION_MISMATCH,"Unsupported graphics transport version");
      if (data.op==="hello") {
        check(!negotiated,E.INVALID_INPUT,"Graphics transport has already been negotiated");
        negotiated=true;
        reply(data.id,{version:VERSION,limits});
        return;
      }
      check(negotiated,E.INVALID_INPUT,"Negotiate the graphics transport before sending commands");
      if (data.op==="createDevice") {
        check(!active && !opening,BUSY,"Graphics worker already owns or is creating a device");
        check(data.backend==="webgl2" || data.backend==="webgpu",E.INVALID_INPUT,"Unknown browser graphics backend");
        check(data.canvas===undefined || (typeof OffscreenCanvas==="function" && data.canvas instanceof OffscreenCanvas),
          E.INVALID_INPUT,"Graphics presentation requires a transferred OffscreenCanvas");
        check(data.canvasFormat===undefined || data.canvasFormat==="rgba8unorm" ||
          (data.backend==="webgpu" && data.canvasFormat==="bgra8unorm"),E.UNSUPPORTED,"Unsupported canvas format");
        const task={id:data.id,abort:new AbortController()};
        opening=task;
        void create(task,{backend:data.backend,canvas:data.canvas,canvasFormat:data.canvasFormat});
        return;
      }
      if (data.op==="cancelDevice") {
        check(id(data.target) && opening?.id===data.target,E.INVALID_INPUT,"No matching device creation is pending");
        cancel(opening);
        reply(data.id,{canceled:true});
        return;
      }
      session=sessionFor(data.device);
      const {device}=session;
      switch (data.op) {
        case "disposeDevice": {
          const failure=retire(session,fault(E.DEVICE_LOST,"Graphics device was disposed"),false);
          if (failure) throw failure;
          reply(data.id,{disposed:true});
          return;
        }
        case "createTexture2D": {
          check(session.resources.size<limits.MAX_TEXTURES,BUSY,"Graphics texture limit reached");
          const bytes=byteCount(data.desc,limits.MAX_RESIDENT_TEXTURE_BYTES-session.bytes,
            "Texture allocation exceeds the graphics worker budget");
          const handle=device.createTexture2D(data.desc);
          session.bytes+=bytes;
          session.resources.set(handle.slot,{generation:handle.generation,bytes,type:handle.type,
            renderTarget:data.desc.renderTarget===true});
          reply(data.id,{handle:{...handle,device:session.token}});
          return;
        }
        case "destroyTexture": {
          const handle=fromWire(session,data.handle);
          const serial=device.destroyTexture(handle);
          session.bytes-=session.resources.get(handle.slot).bytes;
          session.resources.delete(handle.slot);
          reply(data.id,{submittedSerial:serial});
          return;
        }
        case "createImmutableVertexBuffer": {
          check(session.vertexBuffers || session.legacy9VertexBuffers,E.UNSUPPORTED,"Immutable vertex-buffer fixture is disabled");
          check(session.resources.size<limits.MAX_TEXTURES,BUSY,"Graphics resource limit reached");
          const bytes=data.bytes;
          check(bytes instanceof Uint8Array && bytes.buffer instanceof ArrayBuffer &&
            bytes.buffer.byteLength<=Math.min(65536,limits.MAX_TRANSFER_BYTES,limits.MAX_RESIDENT_TEXTURE_BYTES-session.bytes) &&
            bytes.byteOffset===0 && bytes.byteLength===bytes.buffer.byteLength,
            E.INVALID_INPUT,"Immutable vertex buffer requires exact owned bytes within budget");
          const handle=device.createImmutableVertexBuffer(bytes);
          session.bytes+=bytes.byteLength;
          session.resources.set(handle.slot,{generation:handle.generation,bytes:bytes.byteLength,type:handle.type});
          reply(data.id,{handle:{...handle,device:session.token}});
          return;
        }
        case "destroyVertexBuffer": {
          const handle=fromWire(session,data.handle,"vertexbuffer");
          const submittedSerial=device.destroyVertexBuffer(handle);
          session.bytes-=session.resources.get(handle.slot).bytes;
          session.resources.delete(handle.slot);
          reply(data.id,{submittedSerial});
          return;
        }
        case "createImmutableIndexBuffer":
        case "createImmutableIndexBuffer32": {
          const indexWidth=data.op==="createImmutableIndexBuffer32" ? 4 : 2;
          check(session.legacy9IndexBuffers && (indexWidth===2 || session.legacy9Index32),
            E.UNSUPPORTED,"Legacy immutable index-buffer format is disabled");
          check(session.resources.size<limits.MAX_TEXTURES,BUSY,"Graphics resource limit reached");
          const bytes=data.bytes;
          check(bytes instanceof Uint8Array && bytes.buffer instanceof ArrayBuffer && bytes.byteLength>=3*indexWidth &&
            bytes.byteLength%indexWidth===0 &&
            bytes.byteLength<=Math.min(65536,limits.MAX_TRANSFER_BYTES,limits.MAX_RESIDENT_TEXTURE_BYTES-session.bytes) &&
            bytes.byteOffset===0 && bytes.byteLength===bytes.buffer.byteLength,
            E.INVALID_INPUT,"Index buffer requires exact owned bytes of the declared format within budget");
          const handle=indexWidth===2 ? device.createImmutableIndexBuffer(bytes) : device.createImmutableIndexBuffer32(bytes);
          session.bytes+=bytes.byteLength;
          session.resources.set(handle.slot,{generation:handle.generation,bytes:bytes.byteLength,type:handle.type});
          reply(data.id,{handle:{...handle,device:session.token}});
          return;
        }
        case "destroyIndexBuffer": {
          check(session.legacy9IndexBuffers,E.UNSUPPORTED,"Legacy immutable index-buffer fixture is disabled");
          const handle=fromWire(session,data.handle,"indexbuffer");
          const submittedSerial=device.destroyIndexBuffer(handle);
          session.bytes-=session.resources.get(handle.slot).bytes;
          session.resources.delete(handle.slot);
          reply(data.id,{submittedSerial});
          return;
        }
        case "probeVertexBuffer": {
          check(session.vertexBuffers,E.UNSUPPORTED,"Immutable vertex-buffer fixture is disabled");
          const handle=fromWire(session,data.handle,"vertexbuffer");
          beginAsync(session,data.id,()=>device.probeVertexBuffer(handle),"snapshot");
          return;
        }
        case "uploadTexture2D": {
          const bytes=data.upload?.data;
          check(bytes instanceof Uint8Array && bytes.buffer instanceof ArrayBuffer &&
            bytes.buffer.byteLength<=limits.MAX_TRANSFER_BYTES,
            E.INVALID_INPUT,"Graphics upload requires an independent bounded transfer buffer");
          const handle=fromWire(session,data.handle);
          const serial=device.uploadTexture2D(handle,data.region,data.upload);
          reply(data.id,{submittedSerial:serial});
          return;
        }
        case "legacy9ColorWrite": {
          check(session.legacy9 && session.legacy9ColorWrite,E.UNSUPPORTED,"D3D9 color-write fixture is disabled");
          const target=fromWire(session,data.target);
          reply(data.id,{submittedSerial:device.legacy9ColorWrite(target,data.mode,data.mask)});
          return;
        }
        case "legacy9Viewport": {
          check(session.legacy9 && session.legacy9Viewport,E.UNSUPPORTED,"D3D9 viewport fixture is disabled");
          const target=fromWire(session,data.target);
          reply(data.id,{submittedSerial:device.legacy9Viewport(target,data.state)});
          return;
        }
        case "legacy9Scissor": {
          check(session.legacy9 && session.legacy9Scissor,E.UNSUPPORTED,"D3D9 scissor fixture is disabled");
          const target=fromWire(session,data.target);
          reply(data.id,{submittedSerial:device.legacy9Scissor(target,data.state)});
          return;
        }
        case "legacy9Clear":
        case "legacy9Draw": {
          check(session.legacy9,E.UNSUPPORTED,"D3D9 fixture is disabled");
          const target=fromWire(session,data.target);
          if (data.op==="legacy9Draw")
            check(data.bytes instanceof Uint8Array && data.bytes.buffer instanceof ArrayBuffer &&
              data.bytes.byteOffset===0 && data.bytes.buffer.byteLength===60,E.INVALID_INPUT,"Invalid legacy draw staging");
          reply(data.id,{submittedSerial:data.op==="legacy9Clear" ?
            device.legacy9Clear(target,data.color) : device.legacy9Draw(target,data.bytes)});
          return;
        }
        case "legacy9DrawVertexBuffer": {
          check(session.legacy9VertexBuffers,E.UNSUPPORTED,"D3D9 vertex-buffer fixture is disabled");
          const output=fromWire(session,data.target),input=fromWire(session,data.vertices,"vertexbuffer");
          reply(data.id,{submittedSerial:device.legacy9DrawVertexBuffer(output,input,data.offset,data.first)});
          return;
        }
        case "legacy9DrawIndexed":
        case "legacy9DrawIndexedStrip": {
          const strip=data.op==="legacy9DrawIndexedStrip";
          check(session.legacy9IndexBuffers && (!strip || session.legacy9IndexStrip),E.UNSUPPORTED,"D3D9 indexed mode is disabled");
          const target=fromWire(session,data.target),vertices=fromWire(session,data.vertices,"vertexbuffer"),
            indices=fromWire(session,data.indices,"indexbuffer");
          const serial=strip ? device.legacy9DrawIndexedStrip(target,vertices,indices,data.range) :
            device.legacy9DrawIndexed(target,vertices,indices,data.range);
          reply(data.id,{submittedSerial:serial});
          return;
        }
        case "drawFixtureTriangles": {
          check(session.fixtureTriangle && session.vertexBuffers,E.UNSUPPORTED,"Triangle fixture is disabled");
          // Reject wrong owners and types before asynchronously compiling a
          // pipeline, then resolve again immediately before actual submit.
          const target=fromWire(session,data.target);
          const vertices=fromWire(session,data.vertices,"vertexbuffer");
          check(session.resources.get(target.slot).renderTarget,E.UNSUPPORTED,"Fixture attachment is not an RTV");
          fixtureTriangleRange(session.resources.get(vertices.slot).bytes,data.offset,data.first,data.count);
          beginAsync(session,data.id,async()=>{
            let pipeline;
            try { pipeline=await prepareFixtureTriangle(session.token,data.vertex,data.pixel,data.layout); }
            catch (error) {
              throw fault(error?.code==="device-lost" ? E.DEVICE_LOST : E.INVALID_INPUT,
                "Triangle shader tuple is no longer valid for this renderer");
            }
            check(active===session && !device.isLost,E.DEVICE_LOST,"Triangle owner was retired before submission");
            return device.drawFixtureTriangles(fromWire(session,data.target),
              fromWire(session,data.vertices,"vertexbuffer"),data.offset,data.first,data.count,pipeline);
          },"submission");
          return;
        }
        case "clearTexture2D": {
          const serial=device.clearTexture2D(fromWire(session,data.handle),data.color);
          reply(data.id,{submittedSerial:serial});
          return;
        }
        case "copyTexture2D": {
          const source=fromWire(session,data.source), destination=fromWire(session,data.destination);
          const serial=device.copyTexture2D(source,destination,data.sourceRegion,data.destinationOrigin);
          reply(data.id,{submittedSerial:serial});
          return;
        }
        case "presentTexture2D": {
          const serial=device.presentTexture2D(fromWire(session,data.handle));
          reply(data.id,{submittedSerial:serial});
          return;
        }
        case "readTexture2D": {
          byteCount(data.region,limits.MAX_TRANSFER_BYTES,"Graphics readback exceeds the transport limit");
          const handle=fromWire(session,data.handle);
          beginAsync(session,data.id,()=>device.readTexture2D(handle,data.region),"read");
          return;
        }
        case "snapshotTexture2D": {
          const handle=fromWire(session,data.handle);
          check(session.resources.get(handle.slot).bytes<=limits.MAX_TRANSFER_BYTES,E.UNSUPPORTED,
            "Graphics image snapshot exceeds the transport budget");
          beginAsync(session,data.id,()=>device.snapshotTexture2D(handle,data.producerSerial,data.alphaMode),"snapshot");
          return;
        }
        case "waitForSerial":
          beginAsync(session,data.id,()=>device.waitForSerial(data.serial));
          return;
        default:
          throw fault(E.UNSUPPORTED,"Unsupported graphics worker command");
      }
    } catch (error) {
      fail(data.id,error);
      handleLossAfterFailure(session,error);
    }
  }

  port.addEventListener("message",onMessage);
  port.start?.();
  // Shutdown is host-side only; closing the endpoint never sends late packets.
  return function detach() {
    if (closed) return;
    closed=true;
    port.removeEventListener("message",onMessage);
    if (opening) cancel(opening);
    if (active) retire(active,fault(E.DEVICE_LOST,"Graphics endpoint was closed"),false);
  };
}
