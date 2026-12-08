// Opt-in composition handoff for renderer-backed bitmaps. A finished browser
// snapshot owns pixels independently of the guest texture or renderer device.
export function createCompositionSnapshotSheet({paint, onError}={}) {
  if (typeof paint!=="function") throw TypeError("A composition paint function is required");
  let current, generation, pending, closed=false;
  let serial=0;
  const closedBitmaps=new WeakSet();
  function release(bitmap) {
    if (!bitmap || bitmap===current || closedBitmaps.has(bitmap)) return;
    closedBitmaps.add(bitmap);
    bitmap.close();
  }
  function stopPending() {
    const request=pending;
    pending=null;
    request?.abort.abort();
  }
  function beginGeneration(device) {
    if (closed) throw Error("Composition sheet is disposed");
    const next=Object.freeze({device,generation:++serial});
    generation={token:next,sequence:0};
    stopPending();
    return next;
  }
  function invalidate(token) {
    if (generation?.token!==token) return;
    generation=null;
    stopPending();
    // The last ready bitmap remains paintable even if its device was lost.
  }
  async function publish(token,sequence,producerSerial,capture) {
    if (closed || generation?.token!==token || !Number.isSafeInteger(sequence) ||
        sequence<=generation.sequence || !Number.isSafeInteger(producerSerial) || producerSerial<1)
      return false;
    generation.sequence=sequence;
    const last=pending, request={abort:new AbortController()};
    pending=request;
    last?.abort.abort();
    let bitmap;
    try {
      if (pending!==request) return false;
      const snapshot=await capture(request.abort.signal);
      bitmap=snapshot?.bitmap;
      if (!bitmap || closedBitmaps.has(bitmap) || pending!==request || generation?.token!==token || closed) return false;
      if (snapshot.device!==token.device) throw Error("Composition snapshot belongs to a different renderer device");
      if (!Number.isSafeInteger(snapshot.throughSerial) || snapshot.throughSerial<producerSerial)
        throw Error("Composition snapshot completed before its producer submission");
      // Ownership transfer and paint are synchronous in one browser task.
      // Until this succeeds, the previous frame remains the active source.
      paint(bitmap);
      const old=current;
      current=bitmap;
      bitmap=null;
      release(old);
      return true;
    } catch (error) {
      if (pending===request && generation?.token===token && !closed) onError?.(error);
      return false;
    } finally {
      release(bitmap);
      if (pending===request) pending=null;
    }
  }
  function dispose() {
    if (closed) return;
    closed=true;
    generation=null;
    stopPending();
    const old=current;
    current=null;
    release(old);
  }
  return Object.freeze({beginGeneration,invalidate,publish,dispose});
}
