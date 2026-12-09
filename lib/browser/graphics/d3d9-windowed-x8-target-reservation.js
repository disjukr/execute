// Private open transaction for one previously authenticated fixture HWND.
// No renderer/guest activation or bitmap publication calls this module yet.
// The trusted owner supplies the renderer which observed X8, and the scene
// supplies exact surface identity and a resize epoch (including before OPEN).
const status=value=>Object.freeze({status:value});
const busy=status("busy"), stale=status("stale"), unavailable=status("not-available");
const invalid=status("invalid-call"), failed=status("backend-failure");
const object=value=>value!==null && typeof value==="object";
const integer=(value,min,max)=>Number.isSafeInteger(value) && value>=min && value<=max;
const screen=value=>integer(value,1,4096);
const stamp=value=>integer(value,0,Number.MAX_SAFE_INTEGER);
const id=value=>integer(value,1,0xffffffff);

export function reservePrivateD3D9WindowedX8Target({renderer,currentRenderer,owner,currentSurface}) {
  const {generation}=renderer;
  const {identity,hwnd,pid,tid}=owner;
  if (!object(identity) || ![hwnd,pid,tid].every(id) || !integer(generation,1,Number.MAX_SAFE_INTEGER) ||
      [currentRenderer,currentSurface,renderer.isContextLive,renderer.resolveCreate,
        renderer.createTexture2D,renderer.destroyTexture].some(fn=>typeof fn!=="function"))
    throw new TypeError("D3D9 X8 OPEN needs a private renderer and an authenticated surface");

  let pending=null,active=null,retired=false;

  function ownRenderer() {
    return !retired && currentRenderer()===renderer && renderer.generation===generation &&
      renderer.isContextLive()===true && !retired;
  }

  function ownSurface() {
    try {
      if (!ownRenderer()) return null;
      const live=currentSurface();
      return live?.identity===identity && live.hwnd===hwnd && live.pid===pid && live.tid===tid &&
        ownRenderer() ? live : null;
    } catch { return null; }
  }

  function geometry() {
    const live=ownSurface();
    const {width,height,resizeEpoch}=live??{};
    return screen(width) && screen(height) && stamp(resizeEpoch) ? {width,height,resizeEpoch} : null;
  }

  function stillOpening(slot,before) {
    const now=geometry();
    return pending===slot && now!==null && now.width===before.width && now.height===before.height &&
      now.resizeEpoch===before.resizeEpoch;
  }

  function dispose(texture) {
    // Invoke only the allocating renderer's cleanup, even after its session
    // retires. A lost device may already have destroyed its own resources.
    try { void Promise.resolve(renderer.destroyTexture(texture)).catch(()=>{}); } catch { /* retired backend */ }
  }

  function open(request) {
    if (retired) return Promise.resolve(stale);
    if (pending || active) return Promise.resolve(busy);
    let finish;
    const promise=new Promise(resolve=>{finish=resolve;});
    const slot={finish};
    pending=slot;
    void prepare(slot,request);
    return promise;
  }

  async function prepare(slot,request) {
    let result=stale, texture=null;
    try {
      const before=geometry();
      if (!before || pending!==slot) return;
      const admission=renderer.resolveCreate(request,{width:before.width,height:before.height});
      if (admission?.status!=="admitted") {
        result=admission?.status==="invalid-call" ? invalid : unavailable;
        return;
      }
      const {backBufferWidth:width,backBufferHeight:height}=admission;
      if (admission.generation!==generation || !screen(width) || !screen(height) ||
          admission.backBufferFormat!==22 || admission.backBufferCount!==1 ||
          admission.storageFormat!=="rgba8unorm" || admission.targetBytes!==width*height*4) {
        result=unavailable;
        return;
      }
      if (!stillOpening(slot,before)) return;
      texture=await renderer.createTexture2D({width,height,format:"rgba8unorm",renderTarget:true});
      if (!object(texture)) { texture=null; result=failed; return; }
      if (!stillOpening(slot,before)) return;

      const lease=Object.freeze({});
      active={lease,texture};
      texture=null; // ownership transferred to this exact private lease
      result=Object.freeze({status:"opened",lease,width,height});
    } catch { result=failed; }
    finally {
      if (texture) dispose(texture);
      if (pending===slot) {
        pending=null;
        slot.finish(result);
      }
    }
  }

  function close(lease) {
    if (!active || active.lease!==lease) return false;
    const {texture}=active;
    active=null;
    dispose(texture);
    return true;
  }

  return Object.freeze({
    open,
    textureFor(lease) {
      if (!active || active.lease!==lease || !ownSurface() || active?.lease!==lease) return null;
      // Normal resize *after* OPEN doesn't retire a committed backbuffer;
      // the eventual Present owner separately fences the current geometry.
      return active.texture;
    },
    close,
    retire() {
      retired=true;
      if (active) close(active.lease);
      const canceled=pending;
      pending=null;
      canceled?.finish(stale); // don't wait for a late or hung allocation
    },
  });
}
