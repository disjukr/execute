// SPDX-License-Identifier: MIT
import { createPulmuPageCache, pulmuExecutableSections, pulmuExecutableWindow } from "../memory/page-cache.mjs";
import { createPulmuHistory } from "../profile/history.mjs";
import { createPulmuSelections } from "../../tier3/profile/selection.mjs";
import { pulmuPageKey, samePulmuPage } from "../memory/page-key.mjs";
import { validPulmuHints, promotionProfile, promotionWeights } from "../../tier2/promotion/profile.mjs";

// One registry per process group. The bit set is only a hint to avoid
// asking for uncompiled pages. Collisions cost a lookup and cannot select
// code. A worker receives only modules for pages that it actually visits.
export function createPulmuPageRegistry({notify, onEvent, compile, aot, version, autoPasses=false, startupBaselines=128}={}) {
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
  const selections=autoPasses && !compile && typeof version==="string" && version &&
    createPulmuSelections(version,key=>{
      // A CPU may have subscribed during the asynchronous cache read.
      for (const page of buckets.get(key) ?? [])
        for (const sub of page.subscribers) offerSelections(sub);
      advertise(Number(key.split("/").at(-1)));
    });
  let app, storage;
  const send = notify ?? ((worker,message) => {
    Atomics.add(worker.jitNotifications,0,1);
    worker.postMessage(message);
  });

  // Threads share an address space. Sibling processes may map unrelated
  // images at the same VA. Do not retain a DLL beyond its last section.
  const mappings=new WeakMap(), profiles=new WeakMap();
  function locate(owner,base,bytes,selection=false) {
    if (typeof base!=="bigint") return;
    for (const [start,{end,profile}] of mappings.get(owner) ?? []) {
      if (base<start || base>=end) continue;
      const {file,sections,image,scope,cache}=profile, rva=Number(base-start);
      const disk=pulmuExecutableWindow(file,sections,rva,bytes.length);
      if (samePulmuPage(bytes,disk)) return selection ? {rva,profile,size:Number(end-start)} : {image,rva,scope,cache};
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
    if (compile) page.disk ??= locate(owner,base,bytes);
    return page;
  }

  function offerSelections({page,owner,base,id,worker}) {
    // Identical executable pages can occur at unrelated locations.
    // Consult this subscription's mapping, never the shared page.
    const source=locate(owner,base,page.bytes,true);
    const choices=source && selections.query(source,page.key);
    if (choices?.length) send(worker,{kind:"pulmuPages",id,bytes:page.bytes,modules:[],choices});
  }

  function bind(worker,id,source,owner) {
    const page=identify(source,owner);
    history.touch(page);
    let client=clients.get(worker);
    if (!client) clients.set(worker,client=new Map());
    const subscription={worker,id,page};
    page.subscribers.add(subscription);
    client.set(id,subscription);
    if (selections) {
      subscription.owner=owner;
      subscription.base=source.base;
      if (selections.available.has(page.key)) offerSelections(subscription);
    }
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

  function handle(worker,{id,source,artifact,hot,hints,forecast,header,observed,feedback,selection,release:retire},owner) {
    let subscription=clients.get(worker)?.get(id);
    if (retire || source) release(subscription);
    if (retire) return;
    if (source) subscription=bind(worker,id,source,owner);
    const page=subscription?.page;
    if (!page) return;
    if (selection && selections) {
      const source=locate(subscription.owner,subscription.base,page.bytes,true);
      if (source) selections.note(source,page.key,selection);
    }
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
    if (!file || !image || (!compile && !selections)) return;
    let profile=profiles.get(file);
    if (!profile) {
      app ??= image;
      profile={file,image,scope:app+"@"+image,sections:pulmuExecutableSections(file),
        cache:cache ?? (storage ??= createPulmuPageCache())};
      profiles.set(file,profile);
      if (selections) profile.choices=new Map();
      profile.ready=(selections ? selections.load(profile) : prefetch(profile))
        .catch(()=>onEvent?.("failed",1));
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
  function flush() {
    const writes=[history.flush(),selections && selections.flush()].filter(Boolean);
    if (writes.length) return Promise.allSettled(writes);
  }
  return {index,heat,handle,source,close,prepare,map,unmap,flush};
}

// Installation is deliberately lazy. Most threads visit only a few
// blocks of a shared DLL. Their memories, frames and imports stay local.
export function createPulmuPageClient(index,send,promotions=true,heat) {
  // Private paths share Tier 1 branch counters. Automatic jobs also
  // choose an analysis budget after a transfer becomes hot.
  const autoPasses=promotions==="auto";
  const hotPaths=autoPasses || promotions==="paths";
  const callLoops=hotPaths || promotions==="loop";
  if (callLoops) promotions=false;
  let seq=0;
  function image(base,size,handle) { send({kind:"pulmuPageImage",base,size,handle}); }
  const subscribed=new Map();
  function observe(bytes,longMode,maximum,offer,shared=true,base) {
    const {hash,key}=pulmuPageKey(bytes,longMode,maximum,shared);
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
      key,reference,abandon,length:bytes.length,
      charge: heat ? charge : undefined,
      warmed(offset) { return reported?.has(offset); },
      publish(artifact) { post(artifact); },
      prior: autoPasses ? ()=>subscribed.get(id)?.choices : undefined,
      report: autoPasses ? selection=>{
        if (id!==undefined) send({kind:"pulmuPage",id,selection});
      } : undefined,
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

  function receive({id,bytes,modules,choices}) {
    const channel=subscribed.get(id);
    if (!channel || !samePulmuPage(bytes,channel.bytes)) return;
    if (autoPasses && Array.isArray(choices)) channel.choices=choices;
    for (const artifact of modules) channel.offer(artifact);
  }
  return {observe,receive,image,promotions,callLoops,hotPaths,autoPasses,sharedHeat:!!heat};
}
