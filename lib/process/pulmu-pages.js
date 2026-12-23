// SPDX-License-Identifier: MIT
// Page keys only route messages. A module is reusable when both CPUs use
// the same ABI and the complete fetch window matches byte for byte.
export function pulmuPageKey(bytes, longMode, maximum, shared = true) {
  const words = new DataView(bytes.buffer, bytes.byteOffset, bytes.length);
  let hash = 0x811c9dc5;
  let i=0;
  for (;i+4<=bytes.length;i+=4) hash = Math.imul(hash ^ words.getUint32(i,true), 16777619);
  for (;i<bytes.length;++i) hash = Math.imul(hash ^ bytes[i], 16777619);
  return {hash:hash>>>0, key:[+longMode,+shared,maximum,bytes.length,hash>>>0].join("/")};
}

export function samePulmuPage(a,b) {
  if (!a || !b || a.length!==b.length) return false;
  for (let i=0;i<a.length;++i) if (a[i]!==b[i]) return false;
  return true;
}

// One registry per process group. The bit set is only a hint to avoid
// asking for uncompiled pages. Collisions cost a lookup and cannot select
// code. A worker receives only modules for pages that it actually visits.
export function createPulmuPageRegistry({notify, onEvent}={}) {
  const index = new Int32Array(new SharedArrayBuffer(8192));
  const buckets = new Map();
  const clients = new WeakMap();
  const send = notify ?? ((worker,message) => {
    Atomics.add(worker.jitNotifications,0,1);
    worker.postMessage(message);
  });

  function bind(worker, id, source) {
    const {bytes,longMode,maximum,shared=true}=source;
    const {hash,key}=pulmuPageKey(bytes,longMode,maximum,shared);
    let bucket=buckets.get(key);
    if (!bucket) buckets.set(key,bucket=[]);
    let page=bucket.find(page=>samePulmuPage(page.bytes,bytes));
    if (!page) {
      page={bytes,longMode,maximum,shared,hash,key,entries:new Map()};
      bucket.push(page);
    }
    let client=clients.get(worker);
    if (!client) clients.set(worker,client=new Map());
    client.set(id,page);
    if (page.entries.size) {
      const modules=[...new Set(page.entries.values())];
      send(worker,{kind:"pulmuPages",id,bytes:page.bytes,modules});
      onEvent?.("shared",modules.length);
    }
    return page;
  }

  function handle(worker,{id,source,artifact,release}) {
    if (release) { clients.get(worker)?.delete(id); return; }
    const page=source ? bind(worker,id,source) : clients.get(worker)?.get(id);
    if (!page || !artifact) return;
    let added=0;
    for (const rva of artifact.starts) if (!page.entries.has(rva)) {
      page.entries.set(rva,artifact);
      ++added;
    }
    if (added) {
      Atomics.or(index,(page.hash>>>5)%index.length,1<<(page.hash&31));
      onEvent?.("published",added);
    }
  }
  return {index,handle};
}

// Installation is deliberately lazy. Most threads visit only a few
// blocks of a shared DLL. Their memories, frames and imports stay local.
export function createPulmuPageClient(index,send) {
  let seq=0;
  const subscribed=new Map();
  function observe(bytes,longMode,maximum,offer,shared=true) {
    const {hash}=pulmuPageKey(bytes,longMode,maximum,shared);
    let id;
    function post(artifact) {
      const source=id===undefined ? {bytes,longMode,maximum,shared} : undefined;
      if (source) {
        id=++seq;
        subscribed.set(id,{bytes,offer});
      }
      send({kind:"pulmuPage",id,source,artifact});
    }
    if (Atomics.load(index,(hash>>>5)%index.length)&(1<<(hash&31))) post();
    return {
      publish(artifact) { post(artifact); },
      close() {
        if (id===undefined) return;
        subscribed.delete(id);
        send({kind:"pulmuPage",id,release:true});
        id=undefined;
      },
    };
  }

  function receive({id,bytes,modules}) {
    const channel=subscribed.get(id);
    if (!channel || !samePulmuPage(bytes,channel.bytes)) return;
    for (const artifact of modules) channel.offer(artifact);
  }
  return {observe,receive};
}
