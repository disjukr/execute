// SPDX-License-Identifier: MIT
import {VERSIONED_LOCKS} from "../runtime/js/compiler.mjs";
import {createPulmuOptimizer} from "../runtime/js/optimize.mjs";
import {fetchWindow} from "./interval.mjs";
import {pulmuPageKey} from "../runtime/memory/page-key.mjs";
import {packTransfer,returnLinks} from "../runtime/js/paged.mjs";
import {promotionProfile,promotionWeights} from "../tier3/promotion/profile.mjs";

const page = pc => pc & -4096n;

// A trace supplies public entry boundaries only. Always lift from
// this recording's immutable bytes with the current compiler.
export function loopEntries(entries,head,site,body) {
  if (!Array.isArray(entries) || ![head,site].every(x=>x===BigInt.asUintN(32,x)) ||
      page(head)===page(site)) throw Error("Expected two PE32 entries on different pages");
  const rows=entries.filter(e=>(e.tier==="tier1" || e.tier===1) && e.bodyId!=null);
  function owner(pc,thread) {
    const row=rows.filter(e=>BigInt(e.pc)===pc && (thread===undefined || e.thread===thread))
      .sort((a,b)=>Number(b.calls)-Number(a.calls))[0];
    if (!row) throw Error("Missing Tier 1 owner of "+pc.toString(16));
    return row;
  }
  const current=owner(head),b=owner(site,current.thread);
  const a=body===undefined?current:rows.find(e=>e.bodyId===body &&
    e.thread===current.thread && BigInt(e.pc)===head);
  if (!a) throw Error("Missing Tier 1 body for recorded callee");
  if (a.bodyId===b.bodyId) throw Error("Entries already belong to a single body");
  const roots=entry=>[...new Set([BigInt(entry.pc),...rows
    .filter(e=>e.thread===entry.thread && e.bodyId===entry.bodyId).map(e=>BigInt(e.pc))])];
  return checkLoop([roots(a),roots(b)]);
}

function checkLoop(groups) {
  if (groups.flat().some(x=>x!==BigInt.asUintN(32,x)) || new Set(groups.flat()).size>128)
    throw Error("Invalid PE32 loop boundaries");
  return groups;
}

// A saved replay may already carry the ordered roots. Reordering
// siblings from a new trace would change the measured page layout.
export function recordedLoop(profile,head,site) {
  if (profile.callLoop===undefined) return loopEntries(profile.entries,head,site);
  const saved=profile.callLoop;
  if (!Array.isArray(saved) || saved.length!==2 || saved.some(g=>!Array.isArray(g) ||
      !g.length || g.length>128 || g.some(x=>typeof x!=="string" || !/^\d{1,10}$/.test(x))))
    throw Error("Invalid saved call loop");
  const groups=checkLoop(saved.map(g=>g.map(BigInt)));
  if (groups[0][0]!==head || groups[1][0]!==site || page(head)===page(site) ||
      groups.some(g=>new Set(g).size!==g.length)) throw Error("Unexpected saved loop entries");
  return groups;
}

// Keep the original import limit in the compiled module while the
// validation arena itself stays small. A key is a negative filter,
// never permission to reuse executable code or an old translation.
export function importLimit(bytes,wide,minimum,key) {
  if (key===undefined) return minimum;
  const limit=String(key).split("/")[2];
  if (!/^[1-9]\d{0,14}$/.test(limit) || BigInt(limit)<minimum || BigInt(limit)>2n**48n ||
      pulmuPageKey(bytes,wide,BigInt(limit),VERSIONED_LOCKS).key!==key)
    throw Error("Changed loop window or incompatible memory limit");
  return BigInt(limit);
}

// Replay the single public loop actually observed in Tier 1. An
// interior entry in the recording can be a slice boundary. Keep it
// available to the independent fixed graph without adding it to the
// observed page job. Neither bytes nor permissions come from the trace.
export function recordedPageLoop(profile,head) {
  if (!Array.isArray(profile?.entries)) throw Error("Expected a Tier 1 page trace");
  let best;
  for (const row of profile.entries) {
    if ((row?.tier!=="tier1" && row?.tier!==1) || row.bodyId==null ||
        String(row.pc)!==String(head) || row.links!==1 ||
        !Array.isArray(row.blockCounts) || row.blockCounts.length!==1) continue;
    const [record]=row.blockCounts;
    if (!Array.isArray(record) || record.length!==4 || !record.every(Number.isSafeInteger)) continue;
    const [offset,size,visits,taken]=record;
    if (offset!==Number(head&4095n) || size<=0 || size>255 || visits<=0 ||
        visits>0xffffffff || taken<=0 || taken>visits || !(visits>(best?.visits??0))) continue;
    best={offset,size,visits,taken,
      ...(row.pageKey!==undefined && {pageKey:row.pageKey}),
      ...(Number.isSafeInteger(row.bodyBytes) && row.bodyBytes>0 && {bodyBytes:row.bodyBytes})};
  }
  if (!best) throw Error("Missing a single-entry Tier 1 page loop with measured branches");
  return best;
}

// Recreate the baseline summary from the current immutable image.
// Only supply weights through the normal advice validation path.
export function pageTransfer(observed,module) {
  const {offset,size,visits,taken}=observed;
  const body={tier:1,module};
  const page={entries:new Map([[offset,body]])};
  const {advice}=promotionProfile(page,[offset],{blocked:()=>false});
  const word=packTransfer(offset,size,visits,visits+taken);
  const weights=promotionWeights(undefined,new Map([[offset,word]]),advice);
  if (!weights || weights.length!==1 || weights[0]!==word)
    throw Error("Tier 1 page advice does not match the recorded loop");
  return {advice,weights};
}

// Recreate both existing regions once. Replace only the callee binding
// in the second run. Siblings and the continuation use the same modules.
// No mutable windows or external responses may change the source code.
function regionBuilder(module,part,maximum,compare) {
  const optimize=compare?.(part)??createPulmuOptimizer(module);
  return function build(pcs,loop,profile) {
    const base=page(pcs[0]),chunks=new Map(),entries=[];
    for (const pc of pcs) {
      const at=page(pc);
      if (!chunks.has(at)) {
        const bytes=fetchWindow(part,at);
        if (!bytes) {
          // A recording omits pages the guest never touched. Preserve
          // the profile boundary for a cold call. The loop builder can
          // only emit instructions from a supplied immutable window.
          if (loop) entries.push(pc-base);
          continue;
        }
        if (!part.map.get(at).immutable ||
            (bytes.length>4096 && !part.map.get(at+4096n).immutable))
          throw Error("Call loop replay requires immutable code windows");
        chunks.set(at,bytes);
      }
      entries.push(pc-base);
    }
    if (!chunks.has(base) || chunks.size>8) throw Error("Invalid call loop windows");
    const windows=Array.from(chunks,([at,bytes])=>({delta:at-base,length:bytes.length}));
    const result=optimize({bytes:Buffer.concat([...chunks.values()]),entries,windows,edges:[],
      callLoop:loop,tier:loop || profile?"tier3":"tier1",longMode:false,atomicEpoch:true,
      shared:VERSIONED_LOCKS,maximum,...profile});
    if (profile && !result.module) return;
    if (!result.module || !result.starts.includes(pcs[0]-base))
      throw Error("Recorded code does not match the selected "+(loop?"loop":"baseline"));
    const starts=result.starts.filter(x=>x>=0n && x<4096n).map(Number);
    return {base,source:chunks.get(base),module:result.module,tier:result.tier,starts,
      deopt:true,wasmBytes:result.wasmBytes,candidate:result.candidate};
  };
}

function compilePair(module,part,maximum,groups,early,compare) {
  const build=regionBuilder(module,part,maximum,compare);
  const [head,site]=groups.map(g=>g[0]);
  const [callee,caller]=groups.map(pcs=>build(pcs,false));
  const {candidate,...loop}=build([...new Set([head,site,...groups.flat()])],true);
  const rest={...callee,starts:callee.starts.filter(x=>x!==Number(head-callee.base))};
  function pages(bodies) {
    return {promotions:false,observe(bytes,_wide,_limit,offer,_shared,base) {
      for (const body of bodies) if (body.base===base && body.starts.length) {
        if (!body.source.equals(bytes)) throw Error("Changed loop code");
        offer(body);
      }
      return {publish(){},close(){}};
    }};
  }
  const plans=[pages([callee,caller]),pages([loop,rest,caller])];
  if (early) {
    const other={...caller,starts:caller.starts.filter(x=>x!==Number(site-caller.base))};
    // A return through an interior side exit can still visit the
    // prefix even after the larger body owns the callee. Compare
    // both bindings at once without changing either translation.
    plans.push(pages([early,callee,other]),pages([loop,early,rest,other]));
  }
  if (candidate) plans.push(pages([
    {...loop,module:candidate.module,wasmBytes:candidate.wasmBytes},rest,caller,
  ]));
  return plans;
}

// The smaller candidate is a control. Give the generic selector the
// original public labels and votes from the same recorded interval.
// The full loop and reference regions always use the later boundaries.
// No recorded votes become executable bytes or synthetic trip counts.
export function earlyEntry(module,part,maximum,groups,rows) {
  const [head,site]=groups.map(g=>g[0]);
  const first=rows.get(site), second=rows.get(head);
  if (!first || !second) return;
  const floor=Math.min(first.visits,second.visits)/4;
  const pool=[...new Set(groups.flat())].map(pc=>rows.get(pc))
    .filter(row=>row && row!==first && row!==second && row.visits>=floor)
    .sort((a,b)=>b.visits-a.visits);
  const hot=[first,second,...pool];
  const scale=Math.max(1,...hot.map(r=>r.visits/16383)),base=page(site);
  const profile={hotPath:true,edges:returnLinks(hot).map(pc=>pc-base),
    advice:Uint32Array.from(hot,(r,i)=>i+r.size*4096),
    weights:BigUint64Array.from(hot,(r,i)=>packTransfer(i,r.size,r.visits,r.branch,scale))};
  return regionBuilder(module,part,maximum)(hot.map(r=>r.pc),false,profile);
}

export function loopVariants(module,groups,earlier,compare) {
  const cache=new WeakMap();
  const names=earlier?["region","loop","early","overlap"]:["region","loop"];
  if (compare) names.push("candidate");
  return names.map((name,index)=>({
    name,head:groups[0][0],site:groups[1][0],
    prepare(part,maximum) {
      if (!cache.has(part)) cache.set(part,compilePair(module,part,maximum,groups,earlier?.get(part),compare));
      return cache.get(part)[index];
    },
  }));
}
