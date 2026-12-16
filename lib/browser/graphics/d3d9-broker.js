import { createD3D9Runtime } from "./d3d9-runtime.js";

const invalid=0xc000000d, lost=0xc0000008;

async function loadDxt() {
  return (await WebAssembly.instantiateStreaming(fetch("d3d9-dxt.wasm"))).instance;
}

// The server worker admits one call at a time for the owning device. Keep
// draws, state changes, and uploads on that worker. Only the window owner
// can validate the DOM surface, its geometry epoch and the actual presentation.
export function createD3D9Broker(requestHost, create=createD3D9Runtime) {
  let owner, prepared, next=1;
  function release(pid,tid) {
    if (!owner || owner.pid!==pid || (tid!==undefined && owner.tid!==tid)) return;
    const {renderer,hwnd,resource}=owner;
    owner=undefined;
    renderer.dispose();
    // processClosed retires the whole process's surfaces on the UI thread.
    if (tid!==undefined && resource)
      void requestHost({kind:"d3d9Surface",command:6,pid,tid,hwnd,resource}).catch(()=>{});
  }
  async function transfer(q) {
    const {pid,tid,hwnd,resource,command,width,height}=q;
    if (q.kind==="d3d9TextureFilterLimit") {
      const renderer=owner?.renderer ?? (prepared??=create(loadDxt,next));
      return renderer.textureFilterLimit();
    }
    if (command===1) {
      if (owner || next>=0x40000000) return invalid;
      const binding=owner={pid,tid,hwnd,renderer:prepared??create(loadDxt,next)};
      prepared=undefined;
      let bound=false;
      try {
        const token=await binding.renderer.transfer(q);
        if (owner!==binding) return lost;
        if (token!==next) return token;
        binding.resource=token;
        next++;
        const status=await requestHost({kind:"d3d9Surface",command,pid,tid,hwnd,resource,width,height,token,
          fullscreen:!!(q.color&16)});
        if (owner!==binding) return lost;
        bound=status===token;
        return status;
      } finally {
        if (!bound && owner===binding) release(pid);
      }
    }
    const binding=owner;
    if (!binding || binding.pid!==pid || binding.tid!==tid || binding.hwnd!==hwnd ||
        binding.resource!==resource) return lost;
    const {renderer}=binding;
    if (command===6) {
      const status=await renderer.transfer(q);
      if (owner!==binding) return lost;
      if (status) return status;
      owner=undefined;
      return requestHost({kind:"d3d9Surface",command,pid,tid,hwnd,resource});
    }
    if (command===8 || command===11 || (command===14 && width))
      return renderer.transfer({...q,commitLegacy9BufferUpload:()=>owner===binding});
    if (command!==4 && command!==7) return renderer.transfer(q);
    const surface={kind:"d3d9Surface",command,pid,tid,hwnd,resource,width,height};
    const before=await requestHost({...surface,measure:true});
    if (owner!==binding) return lost;
    if (!before || typeof before!=="object") return before || invalid;
    if (command===4) return renderer.transfer({...q,publishLegacy9:async bitmap=>
      owner===binding && await requestHost({...surface,before,bitmap},[bitmap])===0});
    if (next>=0x40000000) return invalid;
    return renderer.transfer({...q,commitLegacy9Reset:async token=>{
      if (owner!==binding || token!==next ||
          await requestHost({...surface,before,token,fullscreen:!!(q.color&16)})!==token || owner!==binding) return false;
      binding.resource=token;
      next++;
      return true;
    }});
  }
  return {transfer,release};
}
