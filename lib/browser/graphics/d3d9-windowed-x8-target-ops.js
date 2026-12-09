// Private one-target lease, granted only by the measured renderer owner.
// Not a guest API, renderer transport, swap chain or general D3D9 device.
import {GraphicsError,GraphicsErrorCode as E} from "./contract.js";

const fault=(code,message)=>new GraphicsError(code,message);
const uint=(value,min,max)=>Number.isSafeInteger(value) && value>=min && value<=max;
const unavailable=Object.freeze({status:"not-available"});
const opaque=value=>value!==null && typeof value==="object";

export function bindMeasuredX8TargetOps({generation,limits,ownerLive,admission,device}) {
  const {maxWidth,maxHeight,maxBytes}=limits;
  let target=null,pending=null,revoked=false,allocating=false;

  function discard(bitmap) {
    if (typeof ImageBitmap==="function" && bitmap instanceof ImageBitmap) bitmap.close();
  }

  function drop(handle) {
    // A device lost before notice can already have disposed the allocation.
    try { device.destroyTexture(handle); } catch { /* its exact owner owns cleanup */ }
  }

  function cancelSnapshot(reason) {
    const current=pending;
    pending=null;
    current?.reject(reason);
  }

  function retire() {
    if (revoked) return;
    revoked=true;
    const old=target;
    target=null;
    cancelSnapshot(fault(E.DEVICE_LOST,"Private X8 owner retired"));
    if (old) drop(old.handle);
  }

  function isContextLive() {
    if (!revoked) {
      try { if (ownerLive()===true && !revoked) return true; } catch { /* unavailable owner */ }
      retire();
    }
    return false;
  }

  function requireLive() {
    if (!isContextLive()) throw fault(E.DEVICE_LOST,"Private X8 owner is no longer live");
  }

  function owned(token) {
    if (!target || target.token!==token) throw fault(E.INVALID_RESOURCE,"Not an owned X8 target");
    return target;
  }

  function createTexture2D(desc) {
    requireLive();
    if (target || allocating) throw fault(E.UNSUPPORTED,"Only one private X8 backbuffer is supported");
    const {width,height,format,renderTarget}=desc??{};
    if (!uint(width,1,4096) || !uint(height,1,4096) || format!=="rgba8unorm" || renderTarget!==true)
      throw fault(E.INVALID_INPUT,"Expected an X8-compatible RGBA8 target extent");
    if (!uint(maxWidth,width,0xffffffff) || !uint(maxHeight,height,0xffffffff) ||
        !uint(maxBytes,width*height*4,Number.MAX_SAFE_INTEGER))
      throw fault(E.UNSUPPORTED,"Private X8 backbuffer exceeds the measured limits");

    allocating=true;
    let handle;
    // Legacy X8 renders to an ordinary WebGL2 RGBA8 texture. The shared
    // renderTarget flag is reserved for the separate BGRA generic clear API.
    try { handle=device.createTexture2D({width,height,format}); }
    finally { allocating=false; }
    if (!opaque(handle)) throw fault(E.BACKEND_FAILURE,"Renderer didn't return an owned X8 texture");
    if (!isContextLive()) {
      drop(handle);
      throw fault(E.DEVICE_LOST,"Private X8 owner retired while allocating");
    }
    const token=Object.freeze({});
    target={token,handle,width,height,serial:0};
    return token;
  }

  function destroyTexture(token) {
    const old=owned(token);
    target=null;
    cancelSnapshot(fault(E.INVALID_RESOURCE,"Private X8 target was destroyed"));
    drop(old.handle);
  }

  function clear(token,color) {
    requireLive();
    if (pending) throw fault(E.UNSUPPORTED,"Private X8 snapshot is still pending");
    const entry=owned(token);
    if (!uint(color,0,0xffffffff)) throw fault(E.INVALID_INPUT,"Expected a DWORD X8 clear color");
    const serial=device.legacy9Clear(entry.handle,color);
    if (!uint(serial,entry.serial+1,Number.MAX_SAFE_INTEGER))
      throw fault(E.BACKEND_FAILURE,"Renderer didn't advance the X8 submission serial");
    requireLive();
    if (target!==entry) throw fault(E.INVALID_RESOURCE,"Private X8 target changed during clear");
    return entry.serial=serial;
  }

  async function completeSnapshot(request,entry,serial) {
    let bitmap;
    try {
      const presented=await device.snapshotTexture2D(entry.handle,serial);
      bitmap=presented?.bitmap;
      if (pending!==request || !isContextLive() || pending!==request) return;
      if (target!==entry) throw fault(E.INVALID_RESOURCE,"Private X8 snapshot target changed");
      if (typeof ImageBitmap!=="function" || !(bitmap instanceof ImageBitmap) ||
          bitmap.width!==entry.width || bitmap.height!==entry.height ||
          !uint(presented.throughSerial,serial,Number.MAX_SAFE_INTEGER))
        throw fault(E.BACKEND_FAILURE,"Renderer didn't return a fenced X8 bitmap");
      pending=null;
      request.resolve({bitmap,throughSerial:presented.throughSerial});
      bitmap=null; // the caller now owns the fenced bitmap
    } catch (error) {
      if (pending===request) {
        pending=null;
        request.reject(error);
      }
    } finally { discard(bitmap); }
  }

  function snapshotTexture2D(token,serial) {
    requireLive();
    if (pending) throw fault(E.UNSUPPORTED,"Private X8 snapshot is still pending");
    const entry=owned(token);
    if (!uint(serial,1,Number.MAX_SAFE_INTEGER) || serial!==entry.serial)
      throw fault(E.INVALID_INPUT,"Private X8 snapshot requires its current clear submission");
    let request;
    const result=new Promise((resolve,reject)=>{request={resolve,reject};});
    pending=request;
    void completeSnapshot(request,entry,serial);
    return result;
  }

  const operations=Object.freeze({
    generation,isContextLive,
    resolveCreate: (request,clientArea)=>isContextLive() ? admission.resolveCreate(request,clientArea) : unavailable,
    createTexture2D,destroyTexture,clear,snapshotTexture2D,
  });
  return Object.freeze({operations,retire});
}
