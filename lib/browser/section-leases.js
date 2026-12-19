// A worker can reuse its own grant between read-only CPU slices. Each
// permit is shared only with the broker. 0 requires a round trip, 1 is an
// idle grant and 2 belongs to a running slice. Stores still commit through
// the broker before any other process can acquire the section lease.
export function reuseSectionLease(permit,message) {
  if (message.op==='sectionBegin') return Atomics.compareExchange(permit,0,1,2)===1;
  return message.op==='sectionEnd' && !message.writes.length && Atomics.compareExchange(permit,0,2,1)===2;
}

export function createSectionLeases(live,respond) {
  let owner;
  const readers=new Set(),waiters=new Set();
  function admit(caller) {
    owner=caller.owner;
    readers.add(caller);
    // With another process queued, the slice must notify us on exit.
    Atomics.store(caller.sectionPermit,0,waiters.size ? 0 : 2);
    respond(caller,0);
  }
  function handoff() {
    if (readers.size) return;
    owner=undefined;
    for (const next of waiters) {
      if (owner && next.owner!==owner) continue;
      waiters.delete(next);
      if (!live(next)) respond(next,0xc000004b);
      else admit(next);
    }
  }
  return {
    begin(caller) {
      // CPUs in the same process share physical memory and emulator locks.
      if (!owner || owner===caller.owner) return admit(caller);
      waiters.add(caller);
      if (waiters.size!==1) return;
      // Race the worker's idle -> active or active -> idle transition.
      // Only an idle permit can be released here. Every active reader
      // now has to report the end of its bounded slice to the broker.
      for (const reader of readers)
        if (Atomics.exchange(reader.sectionPermit,0,0)===1) readers.delete(reader);
      handoff();
    },
    end(caller,writes) {
      if (!readers.has(caller)) return respond(caller,0xc0000022);
      caller.owner.sectionTable.commit(writes);
      if (!waiters.size && live(caller)) Atomics.store(caller.sectionPermit,0,1);
      else {
        Atomics.store(caller.sectionPermit,0,0);
        readers.delete(caller);
        handoff();
      }
      respond(caller,0);
    },
    release(endpoint,tid) {
      const match=caller=>caller.owner===endpoint && (tid===undefined || tid===caller.tid);
      for (const caller of waiters) if (match(caller)) waiters.delete(caller);
      if (owner!==endpoint) return;
      for (const caller of readers) if (match(caller)) {
        Atomics.store(caller.sectionPermit,0,0);
        readers.delete(caller);
      }
      handoff();
    },
  };
}
