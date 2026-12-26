// SPDX-License-Identifier: MIT
import { createPulmuPageCache, pulmuExecutableSections, pulmuExecutableWindow } from "../memory/page-cache.mjs";
import { createPulmuHistory } from "../profile/history.mjs";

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

// A promotion profile contains local block offsets and up to two
// observed targets per instruction, encoded as 1:12:12 bits. An x87
// control or rejection hint contains a bounded count and offset. Never
// accept a sweep marker, an absolute address or another page's PC.
function validPulmuHints(hints) {
  return hints.length>0 && hints.length<=3*4096 && hints.every(n=>
    Number.isInteger(n) && ((n>=0 && n<4096) || (n>=0x1000000 && n<0x2000000) ||
      (n>=0x4000000 && n<0x4040000)));
}

// Read the optional baseline summary only once a CPU nominates a
// promotion. Each word belongs to a published PC on this exact page.
// The high bit is reserved for local guard or split failures. Hints
// may save analysis, but never justify an access or a control transfer.
function promotionProfile(page,entries,history) {
  const rows=new Map(),seen=new Set();
  let costMs=0;
  for (const root of entries) {
    const body=page.entries.get(root);
    if (body?.tier!==1 || seen.has(body)) continue;
    seen.add(body);
    if (Number.isFinite(body.compileMs) && body.compileMs>0) costMs+=body.compileMs;
    if (!(body.module instanceof WebAssembly.Module)) continue;
    const [section,duplicate]=WebAssembly.Module.customSections(body.module,"pulmu:advice");
    if (duplicate || !section || section.byteLength<5 || section.byteLength>513 || section.byteLength%4!==1)
      continue;
    const input=new DataView(section);
    if (input.getUint8(0)!==1) continue;
    for (let i=1;i<section.byteLength && rows.size<128;i+=4) {
      const word=input.getUint32(i,true),pc=word&4095;
      if (!((word>>>12)&255) || ((word>>>24)&15)>8 || word>>>31 || rows.has(pc)) continue;
      const failed=page.failures?.has(pc) || history.blocked(page,pc);
      // On rollback a sibling root may still own this original
      // baseline while the failed PC points at the shared upgrade.
      if (page.entries.get(pc)!==body && !(failed && body.starts.includes(pc))) continue;
      rows.set(pc,failed ? word|0x80000000 : word);
    }
  }
  return {costMs,advice:rows.size ? Uint32Array.from(rows.values()) : undefined};
}

// Prefer actual Tier 1 transfers for this promotion. Such votes neither
// add roots nor survive in the on-disk history. A static summary must
// agree with each boundary on this page and still belong to the same
// baseline. Keep Tier 0 indirect predictions when only visits were counted.
function promotionWeights(prior,measured,advice) {
  if (!measured.size || !advice) return prior;
  const rows=new Map();
  for (const row of prior ?? []) rows.set(Number(row&4095n),row);
  for (const word of advice) {
    const pc=word&4095, row=measured.get(pc);
    if (!row || word>>>31 || Number((row>>26n)&255n)!==((word>>>12)&255)) continue;
    const old=rows.get(pc);
    if (!old && rows.size>=128) continue;
    if (old && ((old^row)&(255n<<26n))===0n) {
      const visits=Number((row>>12n)&16383n)+Number((old>>12n)&16383n);
      const bias=(row>>49n)>=8n ? row : old;
      rows.set(pc,(row&4095n) | BigInt(Math.min(16383,visits))<<12n |
        (old & (511n<<26n)) | (bias>>35n)<<35n);
    } else rows.set(pc,row);
  }
  return rows.size ? BigUint64Array.from(rows.values()) : undefined;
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
      return {module,starts,tier:3,deopt:true,cache:"aot",wasmBytes:item.wasmBytes};
    }
  }
  return {routes,find};
}

// One registry per process group. The bit set is only a hint to avoid
// asking for uncompiled pages. Collisions cost a lookup and cannot select
// code. A worker receives only modules for pages that it actually visits.
export function createPulmuPageRegistry({notify, onEvent, compile, aot, version, startupBaselines=128}={}) {
  const index = new Int32Array(new SharedArrayBuffer(8192));
  // A bounded hint table shared by CPU workers. Each word pairs a tag
  // with a saturating count. Collisions only affect the time at which
  // a worker requests code. They never identify an executable module.
  const heat = new Int32Array(new SharedArrayBuffer(32768*4));
  function advertise(hash) {
    Atomics.or(index,(hash>>>5)%index.length,1<<(hash&31));
  }
  for (const key of aot?.routes.keys() ?? []) advertise(Number(key.split("/").at(-1)));
  const buckets = new Map();
  const clients = new WeakMap();
  const history=createPulmuHistory(version);
  let app, storage;
  const send = notify ?? ((worker,message) => {
    Atomics.add(worker.jitNotifications,0,1);
    worker.postMessage(message);
  });

  // Threads share an address space. Sibling processes may map unrelated
  // images at the same VA. Do not retain a DLL beyond its last section.
  const mappings=new WeakMap(), profiles=new WeakMap();
  function locate(owner,base,bytes) {
    if (typeof base!=="bigint") return;
    for (const [start,{end,profile}] of mappings.get(owner) ?? []) {
      if (base<start || base>=end) continue;
      const {file,sections,image,scope,cache}=profile, rva=Number(base-start);
      const disk=pulmuExecutableWindow(file,sections,rva,bytes.length);
      if (samePulmuPage(bytes,disk)) return {image,rva,scope,cache};
    }
  }
  function identify({bytes,longMode,maximum,shared=true,base},owner) {
    const {hash,key}=pulmuPageKey(bytes,longMode,maximum,shared);
    let bucket=buckets.get(key);
    if (!bucket) buckets.set(key,bucket=[]);
    let page=bucket.find(page=>samePulmuPage(page.bytes,bytes));
    if (!page) {
      page={bytes,longMode,maximum,shared,hash,key,entries:new Map(),subscribers:new Set(),hot:new Map()};
      bucket.push(page);
    }
    page.disk ??= locate(owner,base,bytes);
    return page;
  }

  function bind(worker,id,source,owner) {
    const page=identify(source,owner);
    history.touch(page);
    let client=clients.get(worker);
    if (!client) clients.set(worker,client=new Map());
    const subscription={worker,id,page};
    page.subscribers.add(subscription);
    client.set(id,subscription);
    if (page.entries.size) {
      const modules=[...new Set(page.entries.values())].map(item=>allowed(page,item)).filter(item=>item.starts.length);
      if (modules.length) send(worker,{kind:"pulmuPages",id,bytes:page.bytes,modules});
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
    return subscription;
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

  function allowed(page,artifact) {
    if (artifact.tier!==2 || !page.history) return artifact;
    return {...artifact,starts:artifact.starts.filter(pc=>!history.blocked(page,pc))};
  }

  function deliver(page,artifact) {
    if (!publish(page,artifact)) return;
    for (const {worker,id} of page.subscribers)
      send(worker,{kind:"pulmuPages",id,bytes:page.bytes,modules:[artifact]});
  }

  // Merge concurrent hot entries. A delayed reply must belong to this
  // exact job, including after the last user left and a new one arrived.
  function promote(page,startup=false) {
    if (!compile || page.job) return;
    const entries=[...page.hot.keys()].filter(rva=>!(page.entries.get(rva)?.tier>=2) &&
      !history.blocked(page,rva));
    const observed=new Set();
    const headers=new Set(),measured=new Map();
    let forecast;
    for (const rva of entries) {
      const hot=page.hot.get(rva);
      for (const hint of hot?.hints ?? []) observed.add(hint);
      // Only a baseline that already offered both PCs can nominate a
      // second entry. Do not promote a sibling's unrelated continuation
      // or re-open a site whose assumptions failed.
      const header=hot?.header, baseline=page.entries.get(rva);
      if (baseline?.tier===1 && Number.isInteger(header) && header>=0 && header<4096 &&
          page.entries.get(header)===baseline && !history.blocked(page,header)) headers.add(header);
      if (baseline?.tier===1 && hot?.observed) {
        for (const row of hot.observed) {
          const pc=Number(row&4095n), visits=Number((row>>12n)&16383n);
          const samples=Number(row>>49n), taken=Number((row>>35n)&16383n);
          if (page.entries.get(pc)!==baseline || !visits || !((row>>26n)&255n) ||
              ((row>>34n)&1n) || (samples && samples!==visits) || taken>samples) continue;
          // Multiple nominations can include the same cumulative count.
          const last=measured.get(pc);
          if (!last || visits>Number((last>>12n)&16383n)) measured.set(pc,row);
        }
      }
      if (hot?.forecast && (!forecast || hot.forecast.savedMs>forecast.savedMs)) forecast=hot.forecast;
    }
    for (const header of headers) {
      if (entries.length>=128) break;
      if (!entries.includes(header)) entries.push(header);
    }
    page.hot.clear();
    if (!entries.length) return;
    entries.sort((a,b)=>a-b);
    const {bytes,maximum,longMode,shared}=page;
    const hints=observed.size && observed.size<=3*4096 ? Uint32Array.from(observed) : undefined;
    // Keep the original observations through a park or a promotion
    // from another CPU. This page was matched by its full fetch window.
    // Weights do not confer entry points and never fragment cache keys.
    const profile=entries.join(",")+(hints ? "/"+hints.join(",") : "");
    // Suppress only a definitive failure for this exact shape. A
    // temporary worker error, cancellation, or new header can retry.
    if (page.refused===profile) return;
    const job=page.job={startup};
    const {advice,costMs}=promotionProfile(page,entries,history);
    const weights=promotionWeights(history.weights(page,hints),measured,advice);
    if (!forecast && costMs>0) forecast={costMs,savedMs:0};
    const key="page/"+page.key+"/"+profile;
    const disk=page.disk && [page.disk.image,page.disk.rva,page.key,profile];
    job.request=compile({kind:"pulmuPageCompile",key,bytes,entries,maximum,longMode,shared,disk,hints,weights,forecast,advice,inputHash:page.hash,
      rva:entries[0],tier:"tier2",reason:startup ? "startup" : "promote"},result=>{
      if (page.job!==job) return;
      page.job=undefined;
      if (result.unsupported && profile.length<=4096) page.refused=profile;
      if (result.module && result.starts?.length) {
        deliver(page,allowed(page,{module:result.module,starts:result.starts,tier:2,deopt:result.deopt,
          cache:result.cache,wasmBytes:result.wasmBytes}));
      } else onEvent?.("failed",1);
      if (page.hot.size) promote(page,!!page.preparing);
      page.preparing=false;
    });
  }

  function handle(worker,{id,source,artifact,hot,hints,forecast,header,observed,feedback,release:retire},owner) {
    let subscription=clients.get(worker)?.get(id);
    if (retire || source) release(subscription);
    if (retire) return;
    if (source) subscription=bind(worker,id,source,owner);
    const page=subscription?.page;
    if (!page) return;
    if (feedback) {
      const {pc,reason}=feedback;
      if ((reason==="guard" || reason==="split") && Number.isInteger(pc) && pc>=0 && pc<4096)
        (page.failures ??= new Set()).add(pc);
      history.note(page,feedback);
    }
    if (artifact) {
      history.record(page,artifact,subscription);
      // The registry owns the merged observations. Other CPUs need
      // only the local indirect hints and callable entry metadata.
      if (artifact.weights || artifact.sites) {
        const {weights,sites,...shared}=artifact;
        artifact=shared;
      }
    }
    if (artifact && publish(page,artifact)) {
      // Clients can have subscribed before this entry was compiled,
      // e.g. for a different PC on the same page. The initial reply
      // already covers all older entries.
      for (const subscriber of page.subscribers) {
        if (subscriber.worker===worker && subscriber.id===id) continue;
        send(subscriber.worker,{kind:"pulmuPages",id:subscriber.id,bytes:page.bytes,modules:[artifact]});
        onEvent?.("shared",1);
      }
    }
    // A private baseline spanning two pages can report a hot entry
    // without ever publishing its module under a single-page key.
    if (compile && Number.isInteger(hot) && hot>=0 && hot<4096 && !(page.entries.get(hot)?.tier>=2)) {
      page.hot.set(hot,{hints:hints instanceof Uint32Array && validPulmuHints(hints) ? hints : undefined,forecast,header,
        observed:observed instanceof BigUint64Array && observed.length<=128 ? observed : undefined});
      promote(page);
    }
  }
  // Read only profile keys at launch. Reconstruct file-backed candidates
  // for workers to validate or rebuild. Never wait for them to run the PE.
  function prepare(file,image,cache) {
    if (!file || !image || !compile) return;
    let profile=profiles.get(file);
    if (!profile) {
      app ??= image;
      profile={file,image,scope:app+"@"+image,sections:pulmuExecutableSections(file),
        cache:cache ?? (storage ??= createPulmuPageCache())};
      profiles.set(file,profile);
      profile.ready=prefetch(profile).catch(()=>onEvent?.("failed",1));
    }
    return profile.ready;
  }
  function map(owner,{base,size,handle},file,image,cache) {
    if (typeof base!=="bigint" || !Number.isSafeInteger(size) || size<=0) return;
    const ready=prepare(file,image,cache);
    if (!ready) return;
    let space=mappings.get(owner);
    if (!space) mappings.set(owner,space=new Map());
    space.set(base,{end:base+BigInt(size),handle,profile:profiles.get(file)});
    return ready;
  }
  function unmap(owner,handle) {
    const space=mappings.get(owner);
    for (const [base,mapping] of space ?? [])
      if (mapping.handle===handle) space.delete(base);
  }
  // Limit speculative work independently of the scheduler. Two jobs
  // can start while the loader maps a DLL. A real request for the
  // same entry can still raise or join the in-flight translation.
  const waiting=[];
  let starting=0;
  function warmBaselines() {
    while (waiting.length && starting<2 && startupBaselines>0) {
      const {page}=waiting.shift();
      if (page.replayed || page.job || aot?.routes.has(page.key)) continue;
      const plan=history.baseline(page);
      if (!plan) continue;
      const {entries,hints}=plan;
      const profile=entries.join(",")+"/"+hints.join(",");
      const {bytes,maximum,longMode,shared}=page;
      const disk=[page.disk.image,page.disk.rva,page.key,"tier1",profile];
      page.replayed=true;
      advertise(page.hash);
      --startupBaselines;
      ++starting;
      compile({kind:"pulmuPageCompile",key:"replay/"+page.key+"/"+profile,coverage:page.key,
        bytes,maximum,longMode,shared,entries,hints,weights:history.weights(page,hints),disk,inputHash:page.hash,
        rva:entries[0],tier:"tier1",reason:"startup"},result=>{
        --starting;
        if (result.module && result.starts?.length) {
          const indirect=hints.filter(n=>n>=0x1000000 && n<0x2000000);
          deliver(page,{module:result.module,starts:result.starts,tier:1,indirect,deopt:true,wasmBytes:result.wasmBytes,
            cache:result.cache??"startup",compileMs:result.compileMs??result.elapsed??0});
        } else onEvent?.("failed",1);
        warmBaselines();
      });
    }
    if (!startupBaselines) waiting.length=0;
  }
  async function prefetch({file,image,sections,scope,cache}) {
    const [keys,records]=await Promise.all([cache.list(image),cache.profiles?.(scope)??[]]);
    let deadline=performance.now()+4;
    function candidate(key,rva) {
      if (typeof key!=="string" || key.length>80) return;
      const [mode,shared,limit,length]=key.split("/").map(Number);
      if (!Number.isSafeInteger(limit) || limit<=0 || (shared!==1 && shared!==2)) return;
      const maximum=BigInt(limit);
      const bytes=pulmuExecutableWindow(file,sections,rva,length);
      if (!bytes || pulmuPageKey(bytes,!!mode,maximum,shared).key!==key) return;
      const page=identify({bytes,longMode:!!mode,maximum,shared});
      page.disk ??= {image,rva,scope,cache};
      return page;
    }
    const plans=[];
    for (const record of records) {
      const page=candidate(record?.key,record?.rva);
      if (!page) continue;
      const score=history.restore(page,record);
      if (score>=512) plans.push({page,score});
      if (performance.now()>=deadline) {
        await new Promise(resolve=>setTimeout(resolve,0));
        deadline=performance.now()+4;
      }
    }
    for (const id of keys) {
      if (!Array.isArray(id) || id.length!==4 || id[0]!==image) continue;
      const [,rva,key,profile]=id;
      if (typeof key!=="string" || typeof profile!=="string" || profile.length>131072) continue;
      const [list,encoded,extra]=profile.split("/");
      if (extra!==undefined || !/^\d{1,4}(,\d{1,4})*$/.test(list)) continue;
      let hints;
      if (encoded!==undefined) {
        if (!/^\d{1,8}(,\d{1,8})*$/.test(encoded)) continue;
        const values=encoded.split(",").map(Number);
        if (!validPulmuHints(values)) continue;
        hints=Uint32Array.from(values);
      }
      const entries=list.split(",").map(Number);
      if (!entries.length || entries.length>4096 || entries.some(offset=>offset>=4096)) continue;
      const page=candidate(key,rva);
      if (!page) continue;
      advertise(page.hash);
      for (const entry of entries) page.hot.set(entry,{hints});
      if (page.job) page.preparing=true;
      else promote(page,true);
      if (performance.now()>=deadline) {
        await new Promise(resolve=>setTimeout(resolve,0));
        deadline=performance.now()+4;
      }
    }
    if (plans.length && startupBaselines>0) {
      waiting.push(...plans.sort((a,b)=>b.score-a.score).slice(0,64));
      waiting.sort((a,b)=>b.score-a.score);
      warmBaselines();
    }
  }
  // IDs are scoped to one CPU worker. A closed or unrelated subscription
  // must not provide bytes even if its numeric ID was reused elsewhere.
  function source(worker,id,{longMode,maximum,shared}) {
    const page=clients.get(worker)?.get(id)?.page;
    if (page && page.longMode===longMode && page.maximum===maximum && page.shared===shared)
      return page.bytes;
  }
  return {index,heat,handle,source,close,prepare,map,unmap,flush:history.flush};
}

// Installation is deliberately lazy. Most threads visit only a few
// blocks of a shared DLL. Their memories, frames and imports stay local.
export function createPulmuPageClient(index,send,promotions=true,heat) {
  let seq=0;
  function image(base,size,handle) { send({kind:"pulmuPageImage",base,size,handle}); }
  const subscribed=new Map();
  function observe(bytes,longMode,maximum,offer,shared=true,base) {
    const {hash}=pulmuPageKey(bytes,longMode,maximum,shared);
    let id,reported;
    function reference() {
      if (id!==undefined) return {id};
      id=++seq;
      subscribed.set(id,{bytes,offer});
      return {id,source:{bytes,longMode,maximum,shared,base}};
    }
    function abandon(ref) {
      if (ref.source && ref.id===id) {
        subscribed.delete(id);
        id=undefined;
      }
    }
    function post(artifact,hot,hints,forecast,header,observed) {
      const ref=reference();
      try { send({kind:"pulmuPage",...ref,artifact,hot,hints,forecast,header,observed}); }
      catch (error) { abandon(ref); throw error; }
    }
    function subscribe() {
      if (id===undefined && (Atomics.load(index,(hash>>>5)%index.length)&(1<<(hash&31)))) post();
    }
    // Different mappings of the same page share a score by byte offset.
    // Keep previous local totals across interpreter parking and eviction.
    const seed = hash ^ Math.imul(Number(maximum),0x85ebca6b) ^ ((+shared*2 + +longMode)<<24) ^ bytes.length;
    function charge(offset,visits) {
      // The page may have been published since the first observation.
      subscribe();
      reported ??= new Map();
      const last=reported.get(offset) ?? 0;
      const delta=Math.max(0,visits-last);
      if (delta) reported.set(offset,visits);
      let h=Math.imul(seed^offset,0x9e3779b1);
      h=Math.imul(h^(h>>>16),0x85ebca6b);
      const index=(h^(h>>>16))&(heat.length-1), tag=h&0xffff0000;
      let old=Atomics.load(heat,index);
      for (;;) {
        const n=Math.min(65535,(old&0xffff0000)===tag ? (old&65535)+delta : visits);
        const next=tag|n;
        if (next===old) return Math.max(visits,n);
        const seen=Atomics.compareExchange(heat,index,old,next);
        if (seen===old) return Math.max(visits,n);
        old=seen;
      }
    }
    subscribe();
    return {
      reference,abandon,length:bytes.length,
      charge: heat ? charge : undefined,
      warmed(offset) { return reported?.has(offset); },
      publish(artifact) { post(artifact); },
      // A Tier 1-only client may still share modules and consume DLL
      // packs. Do not arm the per-entry counter without an optimizer.
      promote: promotions ? (hot,hints,forecast,header,observed)=>post(undefined,hot,hints,forecast,header,observed) : undefined,
      feedback: promotions ? feedback=>{
        if (id!==undefined) send({kind:"pulmuPage",id,feedback});
      } : undefined,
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
  return {observe,receive,image,promotions,sharedHeat:!!heat};
}
