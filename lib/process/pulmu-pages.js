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
export function createPulmuPageRegistry({notify, onEvent, compile}={}) {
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
      page={bytes,longMode,maximum,shared,hash,key,entries:new Map(),subscribers:new Set(),hot:new Set()};
      bucket.push(page);
    }
    let client=clients.get(worker);
    if (!client) clients.set(worker,client=new Map());
    const subscription={worker,id,page};
    page.subscribers.add(subscription);
    client.set(id,subscription);
    if (page.entries.size) {
      const modules=[...new Set(page.entries.values())];
      send(worker,{kind:"pulmuPages",id,bytes:page.bytes,modules});
      onEvent?.("shared",modules.length);
    }
    return page;
  }

  function release(subscription) {
    if (!subscription) return;
    const {page,worker,id}=subscription;
    clients.get(worker)?.delete(id);
    page.subscribers.delete(subscription);
    if (!page.subscribers.size && page.job) {
      const job=page.job;
      page.job=undefined;
      page.hot.clear();
      job.request?.cancel();
    }
  }

  function close(worker) {
    for (const subscription of clients.get(worker)?.values() ?? []) release(subscription);
    clients.delete(worker);
  }

  function publish(page,artifact) {
    let added=0;
    for (const rva of artifact.starts) if (Number.isInteger(rva) && rva>=0 && rva<4096 &&
        (page.entries.get(rva)?.tier ?? 0) < (artifact.tier ?? 1)) {
      page.entries.set(rva,artifact);
      ++added;
    }
    if (added) {
      Atomics.or(index,(page.hash>>>5)%index.length,1<<(page.hash&31));
      onEvent?.(artifact.tier===2 ? "optimized" : "published",added);
    }
    return added;
  }

  // Merge concurrent hot entries. A delayed reply must belong to this
  // exact job, including after the last user left and a new one arrived.
  function promote(page) {
    if (!compile || page.job) return;
    const entries=[...page.hot].filter(rva=>page.entries.get(rva)?.tier===1).sort((a,b)=>a-b);
    page.hot.clear();
    if (!entries.length) return;
    const job=page.job={};
    const {bytes,maximum,longMode,shared}=page;
    const key="page/"+page.key+"/"+entries.join(",");
    job.request=compile({kind:"pulmuPageCompile",key,bytes,entries,maximum,longMode,shared,
      rva:entries[0],tier:"tier2",reason:"promote"},result=>{
      if (page.job!==job) return;
      page.job=undefined;
      if (result.module && result.starts?.length) {
        const artifact={module:result.module,starts:result.starts,tier:2};
        if (publish(page,artifact)) {
          for (const {worker,id} of page.subscribers)
            send(worker,{kind:"pulmuPages",id,bytes,modules:[artifact]});
        }
      } else onEvent?.("failed",1);
      if (page.hot.size) promote(page);
    });
  }

  function handle(worker,{id,source,artifact,hot,release:retire}) {
    const subscription=clients.get(worker)?.get(id);
    if (retire || source) release(subscription);
    if (retire) return;
    const page=source ? bind(worker,id,source) : subscription?.page;
    if (!page) return;
    if (artifact) publish(page,artifact);
    if (hot!==undefined && compile && page.entries.get(hot)?.tier===1) {
      page.hot.add(hot);
      promote(page);
    }
  }
  return {index,handle,close};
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
      promote(hot) { if (id!==undefined) send({kind:"pulmuPage",id,hot}); },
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
