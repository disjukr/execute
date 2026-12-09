// Explicitly private renderer-owner bridge. No runtime/worker transport or
// guest entry imports this module. Its one-time 2D sample is a test of a
// fenced WebGL presentation, not a rendering or readback fallback.
import {bindD3D9WindowedX8Admission} from "./d3d9-windowed-x8-admission.js";
import {createWebGL2Renderer} from "./webgl2-textures.js";

const width=11,height=7;
const expected=Object.freeze([92,57,162,255]);
const pixelMatches=rgba=>rgba?.length===4 && expected.every((value,index)=>rgba[index]===value);

function openBrowserProbe() {
  if (typeof OffscreenCanvas!=="function" || typeof ImageBitmap!=="function") return null;
  // The probe and its sampling surface are never attached to an app window.
  const canvas=new OffscreenCanvas(width,height);
  const renderer=createWebGL2Renderer(canvas,{d3d9Fixture:true,d3d9WindowedX8Probe:true});
  // getContext returns the already-owned WebGL2 context on this private
  // canvas. Never try a different backend or a different rendering surface.
  const context=canvas.getContext("webgl2");
  if (!context || !renderer.probeD3D9WindowedX8) {
    renderer.dispose();
    return null;
  }
  return {
    lost:renderer.lost,
    live:()=>!context.isContextLost(),
    dispose:renderer.dispose,
    async sample() {
      const measured=await renderer.probeD3D9WindowedX8();
      const {bitmap,backBufferFormat,storageFormat}=measured;
      try {
        if (!(bitmap instanceof ImageBitmap) || bitmap.width!==width || bitmap.height!==height ||
            measured.width!==width || measured.height!==height) return null;
        const scan=new OffscreenCanvas(width,height).getContext("2d",{willReadFrequently:true});
        if (!scan) return null;
        scan.drawImage(bitmap,0,0);
        const rgba=Array.from(scan.getImageData(width>>1,height>>1,1,1).data);
        return {width,height,backBufferFormat,storageFormat,rgba};
      } finally { bitmap?.close(); }
    },
  };
}

/** Pure owner/lifecycle coordination; the injected opening seam is internal. */
export function managePrivateD3D9X8Probes(openProbe) {
  let active=null,generation=0,opening=false;
  return Object.freeze({
    open({displayMode,limits}) {
      if (active || opening || generation===Number.MAX_SAFE_INTEGER) return null;
      let probe;
      opening=true;
      try { probe=openProbe(); }
      catch { return null; }
      finally { opening=false; }
      if (!probe) return null;
      if ([probe.live,probe.sample,probe.dispose,probe.lost?.then].some(fn=>typeof fn!=="function")) {
        try { probe.dispose?.(); } catch { /* no partial owner */ }
        return null;
      }

      const owner=Object.freeze({generation:++generation});
      active=owner;
      let observation=null;
      const live=()=>active===owner && probe.live()===true;
      const admission=bindD3D9WindowedX8Admission({
        owner,backend:"webgl2",generation:owner.generation,displayMode,limits,
        currentOwner:()=>active,isContextLive:live,
        async observe() {
          if (!live()) return null;
          const sample=await probe.sample();
          if (!live() || sample?.width!==width || sample.height!==height ||
              sample.backBufferFormat!==22 || sample.storageFormat!=="rgba8unorm" ||
              !pixelMatches(sample.rgba)) return null;
          observation=Object.freeze({generation:owner.generation,rgba:Object.freeze(Array.from(sample.rgba))});
          return {kind:"windowed-x8-presentation",owner,generation:owner.generation,width,height,
            backBufferFormat:22,storageFormat:"rgba8unorm",clear:"verified",present:"verified"};
        },
      });
      function close() {
        if (active!==owner) return;
        active=null;
        observation=null;
        admission.retire();
        try { probe.dispose(); } catch { /* lost renderers cannot be reused */ }
      }
      void probe.lost.then(close,close);
      return Object.freeze({
        generation:owner.generation,
        async verify() {
          try { return await admission.verify() && live() ? observation : null; }
          catch { return null; }
        },
        checkType:admission.checkType,
        resolveCreate:admission.resolveCreate,
        close,
      });
    },
  });
}

// No generic/default entry or injected bitmap verifier uses this factory.
export function createPrivateD3D9WindowedX8Owners() {
  return managePrivateD3D9X8Probes(openBrowserProbe);
}
