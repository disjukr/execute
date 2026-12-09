// Internal admission for a single privately owned X8 renderer session. No
// guest/export/transport wiring. The owner must observe actual allocation,
// clear and fenced presentation before returning a receipt; WebGL discovery
// and renderer method presence alone are not observations.
import {
  checkD3D9WindowedX8Type,
  describeD3D9WindowedX8,
  resolveD3D9WindowedX8Create,
} from "./d3d9-windowed-x8.js";

/**
 * @typedef {{ owner: object, kind: "windowed-x8-presentation", generation: number,
 *   width: number, height: number, backBufferFormat: 22, storageFormat: "rgba8unorm",
 *   clear: "verified", present: "verified" }} X8ProbeReceipt
 */

/**
 * Bind only from the trusted renderer owner. currentOwner returns the exact
 * active local identity (not a number or a structurally equal clone).
 * isContextLive must use a synchronous renderer-side check; the owner also
 * calls retire when it sees loss, disposal or replacement. Probe callers
 * never supply the measurement. The observer retains all graphics resources.
 *
 * @param {{ owner: object, currentOwner: () => object | null,
 *   isContextLive: () => boolean, observe: () => Promise<X8ProbeReceipt | null>,
 *   backend: string, generation: number, displayMode: {width: number, height: number,
 *   format: number, refreshRate: number}, limits: {maxWidth: number, maxHeight: number,
 *   maxBytes: number} }} scope
 */
export function bindD3D9WindowedX8Admission(scope) {
  const {owner,currentOwner,isContextLive,observe,backend,generation,displayMode,limits}=scope;
  if (!owner || typeof owner!=="object" || [currentOwner,isContextLive,observe].some(fn=>typeof fn!=="function"))
    throw new TypeError("D3D9 X8 admission requires a private renderer owner and observation hooks");

  const mode={...displayMode}, bounds={...limits};
  let closed=false, descriptor=null, pending=null, attempted=false;

  function retire() {
    closed=true;
    descriptor=null;
    const canceled=pending;
    pending=null;
    canceled?.finish(false);
  }

  function live() {
    if (closed) return false;
    try {
      if (currentOwner()===owner && isContextLive()===true && currentOwner()===owner && !closed) return true;
    } catch { /* no proof if the owner can no longer check this context */ }
    retire();
    return false;
  }

  function verify() {
    if (!live() || backend!=="webgl2" || !Number.isSafeInteger(generation) || generation<1)
      return Promise.resolve(false);
    if (pending) return pending.promise;
    if (attempted) return Promise.resolve(descriptor!==null);
    attempted=true;
    let finish;
    const promise=new Promise(resolve=>{finish=resolve;});
    const attempt={promise,finish};
    pending=attempt;
    // One observation per owner; don't retry or switch API families here.
    // Retiring the gate settles the caller even if the observer hangs.
    void observeOnce(attempt);
    return promise;
  }

  async function observeOnce(attempt) {
    let confirmed=null;
    try {
      if (live()) {
        const probe=await observe();
        if (live() && probe?.owner===owner && probe.kind==="windowed-x8-presentation" &&
            probe.width<=32 && probe.height<=32) {
          confirmed=describeD3D9WindowedX8({backend,generation,displayMode:mode,limits:bounds,probe});
        }
      }
    } catch { /* failed observation cannot advertise a profile */ }
    if (pending!==attempt || !live()) return;
    pending=null;
    descriptor=confirmed;
    attempt.finish(descriptor!==null);
  }

  return Object.freeze({
    verify,
    retire,
    checkType(request) {
      return checkD3D9WindowedX8Type(live()?descriptor:null,generation,request);
    },
    resolveCreate(request,clientArea) {
      return resolveD3D9WindowedX8Create(live()?descriptor:null,generation,request,clientArea);
    },
  });
}
