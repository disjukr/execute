// SPDX-License-Identifier: MIT
import { createPulmuPageCache, pulmuExecutableSections, pulmuExecutableWindow } from "./pulmu-page-cache.js";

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

// Pack metadata is part of the trusted build. Its compact keys only
// route the request. Check the complete live fetch window before asking
// the browser to compile the authenticated payload.
export function createPulmuAot(manifest, packs) {
  const routes = new Map();
  for (const [family,rows] of Object.entries(manifest.pages ?? {})) {
    for (const [key,index] of rows) {
      if (!routes.has(key)) routes.set(key,[]);
      routes.get(key).push({family,index});
    }
  }
  async function find(page) {
    for (const {family,index} of routes.get(page.key) ?? []) {
      const item = await packs.find(family,index);
      if (!item || !samePulmuPage(page.bytes,item.source)) continue;
      const module = await item.compile();
      const [table] = WebAssembly.Module.customSections(module,"pulmu.starts");
      if (!table?.byteLength || table.byteLength%2) continue;
      const data = new DataView(table), starts = [];
      for (let i=0;i<data.byteLength;i+=2) {
        const pc = data.getUint16(i,true);
        if (pc>=4096 || (starts.length && starts.at(-1)>=pc)) return;
        starts.push(pc);
      }
      return {module,starts,tier:3,deopt:true,cache:"aot"};
    }
  }
  return {routes,find};
}

// One registry per process group. The bit set is only a hint to avoid
// asking for uncompiled pages. Collisions cost a lookup and cannot select
// code. A worker receives only modules for pages that it actually visits.
export function createPulmuPageRegistry({notify, onEvent, compile, aot}={}) {
  const index = new Int32Array(new SharedArrayBuffer(8192));
  function advertise(hash) {
    Atomics.or(index,(hash>>>5)%index.length,1<<(hash&31));
  }
  for (const key of aot?.routes.keys() ?? []) advertise(Number(key.split("/").at(-1)));
  const buckets = new Map();
  const clients = new WeakMap();
  const send = notify ?? ((worker,message) => {
    Atomics.add(worker.jitNotifications,0,1);
    worker.postMessage(message);
  });

  let root;
  function identify({bytes,longMode,maximum,shared=true,rva}) {
    const {hash,key}=pulmuPageKey(bytes,longMode,maximum,shared);
    let bucket=buckets.get(key);
    if (!bucket) buckets.set(key,bucket=[]);
    let page=bucket.find(page=>samePulmuPage(page.bytes,bytes));
    if (!page) {
      page={bytes,longMode,maximum,shared,hash,key,entries:new Map(),subscribers:new Set(),hot:new Set()};
      bucket.push(page);
    }
    if (root && rva!==undefined && page.rva===undefined) {
      const disk=pulmuExecutableWindow(root.file,root.sections,rva,bytes.length);
      if (samePulmuPage(bytes,disk)) page.rva=rva;
    }
    return page;
  }

  function bind(worker,id,source) {
    const page=identify(source);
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
    if (!page.checked && aot?.routes.has(page.key)) {
      page.checked=true;
      aot.find(page).then(result=>{
        if (!result || !publish(page,result)) return;
        for (const {worker,id} of page.subscribers)
          send(worker,{kind:"pulmuPages",id,bytes:page.bytes,modules:[result]});
      }).catch(()=>onEvent?.("failed",1));
    }
    return page;
  }

  function release(subscription) {
    if (!subscription) return;
    const {page,worker,id}=subscription;
    clients.get(worker)?.delete(id);
    page.subscribers.delete(subscription);
    if (!page.subscribers.size && page.job && !page.job.startup) {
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
      advertise(page.hash);
      onEvent?.(artifact.tier===3 ? "precompiled" : artifact.tier===2 ? "optimized" : "published",added);
    }
    return added;
  }

  // Merge concurrent hot entries. A delayed reply must belong to this
  // exact job, including after the last user left and a new one arrived.
  function promote(page,startup=false) {
    if (!compile || page.job) return;
    const entries=[...page.hot].filter(rva=>startup ? !(page.entries.get(rva)?.tier>=2) : page.entries.get(rva)?.tier===1).sort((a,b)=>a-b);
    page.hot.clear();
    if (!entries.length) return;
    const job=page.job={startup};
    const {bytes,maximum,longMode,shared}=page;
    const key="page/"+page.key+"/"+entries.join(",");
    const disk=page.rva===undefined ? undefined : [root.image,page.rva,page.key,entries.join(",")];
    job.request=compile({kind:"pulmuPageCompile",key,bytes,entries,maximum,longMode,shared,disk,
      rva:entries[0],tier:"tier2",reason:startup ? "startup" : "promote"},result=>{
      if (page.job!==job) return;
      page.job=undefined;
      if (result.module && result.starts?.length) {
        const artifact={module:result.module,starts:result.starts,tier:2,deopt:result.deopt,cache:result.cache};
        if (publish(page,artifact)) {
          for (const {worker,id} of page.subscribers)
            send(worker,{kind:"pulmuPages",id,bytes,modules:[artifact]});
        }
      } else onEvent?.("failed",1);
      if (page.hot.size) promote(page,!!page.preparing);
      page.preparing=false;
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
  // Read only profile keys at launch. Reconstruct file-backed candidates
  // for workers to validate or rebuild. Never wait for them to run the PE.
  async function prepare(file,image,cache=createPulmuPageCache()) {
    if (!file || !image || !compile) return;
    const sections=pulmuExecutableSections(file);
    root={file,image,sections};
    const keys=await cache.list(image);
    let deadline=performance.now()+4;
    for (const id of keys) {
      if (!Array.isArray(id) || id.length!==4 || id[0]!==image) continue;
      const [,rva,key,list]=id;
      if (typeof key!=="string" || typeof list!=="string" || !/^\d{1,4}(,\d{1,4})*$/.test(list)) continue;
      const [mode,shared,limit,length]=key.split("/").map(Number);
      if (!Number.isSafeInteger(limit) || limit<=0 || !shared) continue;
      const maximum=BigInt(limit);
      const bytes=pulmuExecutableWindow(file,sections,rva,length);
      if (!bytes || pulmuPageKey(bytes,!!mode,maximum,true).key!==key) continue;
      const entries=list.split(",").map(Number);
      if (!entries.length || entries.some(offset=>offset>=4096)) continue;
      const page=identify({bytes,longMode:!!mode,maximum,rva});
      advertise(page.hash);
      for (const entry of entries) page.hot.add(entry);
      if (page.job) page.preparing=true;
      else promote(page,true);
      if (performance.now()>=deadline) {
        await new Promise(resolve=>setTimeout(resolve,0));
        deadline=performance.now()+4;
      }
    }
  }
  return {index,handle,close,prepare};
}

// Installation is deliberately lazy. Most threads visit only a few
// blocks of a shared DLL. Their memories, frames and imports stay local.
export function createPulmuPageClient(index,send) {
  let seq=0, main;
  function image(base,size) { main={base,end:base+BigInt(size)}; }
  const subscribed=new Map();
  function observe(bytes,longMode,maximum,offer,shared=true,base) {
    const {hash}=pulmuPageKey(bytes,longMode,maximum,shared);
    let id;
    function post(artifact) {
      const rva=main && base>=main.base && base<main.end ? Number(base-main.base) : undefined;
      const source=id===undefined ? {bytes,longMode,maximum,shared,rva} : undefined;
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
  return {observe,receive,image};
}
