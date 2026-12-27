// SPDX-License-Identifier: MIT
import {VERSIONED_LOCKS} from "../runtime/js/compiler.mjs";
import {createPulmuOptimizer} from "../runtime/js/optimize.mjs";
import {fetchWindow} from "./interval.mjs";

const page = pc => pc & -4096n;

// A trace supplies public entry boundaries only. Always lift from
// this recording's immutable bytes with the current compiler.
export function loopEntries(entries,head,site) {
  if (!Array.isArray(entries) || ![head,site].every(x=>x===BigInt.asUintN(32,x)) ||
      page(head)===page(site)) throw Error("Expected two PE32 entries on different pages");
  const rows=entries.filter(e=>(e.tier==="tier1" || e.tier===1) && e.bodyId!=null);
  function owner(pc,thread) {
    const row=rows.filter(e=>BigInt(e.pc)===pc && (thread===undefined || e.thread===thread))
      .sort((a,b)=>Number(b.calls)-Number(a.calls))[0];
    if (!row) throw Error("Missing Tier 1 owner of "+pc.toString(16));
    return row;
  }
  const a=owner(head),b=owner(site,a.thread);
  if (a.bodyId===b.bodyId) throw Error("Entries already belong to a single body");
  const roots=entry=>[...new Set([BigInt(entry.pc),...rows
    .filter(e=>e.thread===entry.thread && e.bodyId===entry.bodyId).map(e=>BigInt(e.pc))])];
  const groups=[roots(a),roots(b)];
  if (groups.flat().some(x=>x!==BigInt.asUintN(32,x)) || new Set(groups.flat()).size>128)
    throw Error("Invalid PE32 loop boundaries");
  return groups;
}

// Recreate both existing regions once. Replace only the callee binding
// in the second run. Siblings and the continuation use the same modules.
// No mutable windows or external responses may change the source code.
function compilePair(module,part,maximum,groups) {
  const optimize=createPulmuOptimizer(module);
  const [head,site]=groups.map(g=>g[0]);
  function build(pcs,loop) {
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
      callLoop:loop,tier:loop?"tier2":"tier1",longMode:false,atomicEpoch:true,shared:VERSIONED_LOCKS,maximum});
    if (!result.module || !result.starts.includes(pcs[0]-base))
      throw Error("Recorded code does not match the selected "+(loop?"loop":"baseline"));
    const starts=result.starts.filter(x=>x>=0n && x<4096n).map(Number);
    return {base,source:chunks.get(base),module:result.module,tier:result.tier,starts,
      deopt:true,wasmBytes:result.wasmBytes};
  }
  const [callee,caller]=groups.map(pcs=>build(pcs,false));
  const loop=build([...new Set([head,site,...groups.flat()])],true);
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
  return [pages([callee,caller]),pages([loop,rest,caller])];
}

export function loopVariants(module,groups) {
  const cache=new WeakMap();
  return ["region","loop"].map((name,index)=>({
    name,head:groups[0][0],site:groups[1][0],
    prepare(part,maximum) {
      if (!cache.has(part)) cache.set(part,compilePair(module,part,maximum,groups));
      return cache.get(part)[index];
    },
  }));
}
