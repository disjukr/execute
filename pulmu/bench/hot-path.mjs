// SPDX-License-Identifier: MIT
import {VERSIONED_LOCKS} from "../runtime/js/compiler.mjs";
import {packTransfer, returnLinks} from "../runtime/js/paged.mjs";
import {expandTransfers,orderTransfers} from "../tier2/trace/demand.mjs";
import {createPulmuOptimizer} from "../runtime/js/optimize.mjs";
import {fetchWindow} from "./interval.mjs";

const page = pc => pc & -4096n;

function source(part,base) {
  const bytes=fetchWindow(part,base);
  if (!bytes || !part.map.get(base).immutable ||
      (bytes.length>4096 && !part.map.get(base+4096n).immutable)) return;
  return bytes;
}

// The live guest log supplies boundaries and transition order. Measure
// actual votes on one independent Tier 1 pass. Never substitute a count
// inferred from the loop trip count or from native branch offsets.
export function pathTraining(module,part,wide,desc,compare) {
  const optimize=compare?.(part)??createPulmuOptimizer(module);
  function baseline(maximum,training) {
    const bodies=new Map();
    for (const [base,roots] of desc.roots) {
      const bytes=source(part,base);
      if (!bytes || roots.size>128) continue;
      const entries=Array.from(roots,pc=>Number(pc-base));
      const result=optimize({bytes,entries,hints:Uint32Array.from(entries),longMode:wide,
        tier:"tier1",maximum,shared:VERSIONED_LOCKS,advice:training?"returns":false});
      if (result.module) bodies.set(base,{bytes,result});
    }
    return bodies;
  }
  function pages(bodies,training,path) {
    return {promotions:false,hotPaths:training,observe(bytes,_wide,_limit,offer,_shared,base) {
      const body=bodies.get(base);
      if (body) {
        if (!body.bytes.equals(bytes)) throw Error("Changed training window");
        if (path?.base===base) {
          offer(path.result);
          const starts=body.result.starts.filter(i=>i!==path.offset);
          if (starts.length) offer({...body.result,starts});
        } else offer(body.result);
      }
      return {publish(){},close(){}};
    }};
  }
  const training={name:"training",prepare(_,maximum) {
    return pages(baseline(maximum,true),true);
  }};
  function choose(maximum,rows,seed) {
    const candidates=new Map();
    // Locate the next *entered* body on the recorded path, skipping
    // labels executed entirely inside a baseline. Each replay baseline
    // owns one page. Only an observed return or frequent handoff can
    // bring another owner into the private job.
    let prior;
    for (let i=0;i<part.retired;++i) {
      const pc=part.pcs[i], row=rows.get(pc);
      if (!row?.entries) continue;
      if (prior && prior.pc!==pc && page(prior.pc)!==page(pc) && prior.visits>=8) {
        let edges=candidates.get(prior.pc);
        if(!edges) candidates.set(prior.pc,edges=new Map());
        edges.set(pc,(edges.get(pc)??0)+1);
      }
      prior=row;
    }
    const seeds=[];
    for (const [head,counts] of candidates) {
      const [site,count]=[...counts].sort((a,b)=>b[1]-a[1])[0];
      const crossings=Math.min(count,rows.get(head).entries,rows.get(site).entries);
      if (crossings>=4) seeds.push({head,site,count:crossings,entries:rows.get(head).entries});
      if (crossings>=4 && crossings*4>=rows.get(head).entries*3) rows.get(head).peer=site;
    }
    seeds.sort((a,b)=>b.count-a.count);
    if (seed) {
      // A previous optimization can enter a block that is internal
      // to this replay's single-page baseline. Select it only if the
      // recorded PCs and the baseline agree on the actual handoff.
      const {head,site}=seed;
      const row=rows.get(head);
      if (!row || !rows.has(site) || page(head)===page(site)) return;
      // A continuation can branch twice on its own baseline page
      // before actually handing off to the next module. Require the
      // transition observed in the training run in that case.
      let count;
      if(seed.handoff) {
        // A same-page CALL label can also be a public entry. Walk
        // to the first page crossing and count that handoff once.
        count=0;
        let pending=false;
        for (const pc of part.pcs) {
          if(pc===head) pending=true;
          else if(pending && page(pc)!==page(head)) {
            if(pc===site) count++;
            pending=false;
          }
        }
        count=Math.min(count,row.entries,rows.get(site).entries);
      } else {
        count=0;
        for(let i=0;i+row.size<part.retired;i++)
          if (part.pcs[i]===head && part.pcs[i+row.size]===site) count++;
        count=Math.min(count,row.visits,rows.get(site).visits);
      }
      if (count<4) return;
      seeds.length=0;
      seeds.push({head,site,count,entries:row.entries});
    }
    for(const {head,site,count,entries:entered} of seeds.slice(0,16)) {
      const base=page(head), chunks=new Map(), selected=[];
      const pool=new Map();
      function collect(pc) {
        const owner=page(pc);
        if (!rows.has(pc) || !source(part,owner)) return false;
        for (const row of rows.values()) if (page(row.pc)===owner) pool.set(row.pc,row);
        return true;
      }
      if (!collect(head) || !collect(site)) continue;
      const owners=new Set(pool.keys());
      if (!seed?.pairOnly) expandTransfers(pool,rows.get(head),rows.get(site),collect);
      const sorted=[rows.get(head),rows.get(site),...[...pool.values()]
        .filter(row=>row.pc!==head && row.pc!==site).sort((a,b)=>b.visits-a.visits)];
      for (const row of sorted) {
        const at=page(row.pc);
        if(!chunks.has(at)) {
          const window=source(part,at);
          if(!window) continue;
          chunks.set(at,window);
        }
        selected.push(row);
        if(selected.length===128) break;
      }
      if (selected[0]?.pc!==head || selected[1]?.pc!==site) continue;
      const windows=Array.from(chunks,([at,bytes])=>({delta:at-base,length:bytes.length}));
      const pairCount=orderTransfers(selected,owners);
      const entries=selected.map(row=>row.pc-base);
      const scale=Math.max(1,...selected.map(row=>row.visits/16383));
      const result=optimize({bytes:Buffer.concat([...chunks.values()]),windows,entries,pairCount,
        edges:returnLinks(selected).map(pc=>pc-base),longMode:wide,maximum,tier:"tier2",atomicEpoch:true,shared:VERSIONED_LOCKS,hotPath:true,measure:true,
        weights:BigUint64Array.from(selected,(r,i)=>packTransfer(i,r.size,r.visits,r.branch,scale)),
        advice:Uint32Array.from(selected,(r,i)=>i+r.size*4096)});
      if (!result.module) continue;
      if(result.starts.length!==1 || result.starts[0]!==entries[0]) throw Error("Unexpected path entry");
      const offset=Number(head-base);
      const path={base,offset,result:{...result,starts:[offset]}};
      const initial=baseline(maximum,false);
      for(const item of [head,site]) {
        if (!initial.get(page(item))?.result.starts.includes(Number(item-page(item))))
          throw Error("Missing baseline entry in path replay");
      }
      const plans=[pages(initial,false),pages(initial,false,path)];
      if (result.candidate) plans.push(pages(initial,false,{
        base,offset,result:{...result.candidate,starts:[offset]},
      }));
      return {head,site,plans,
        selected:{head:head.toString(16),site:site.toString(16),crossings:count,entries:entered,blocks:result.metrics.blocks,
          calls:result.metrics.traceCalls,x87:result.metrics.traceX87,loop:result.metrics.traceLoops,
          bytes:result.wasmBytes,compileMs:result.compileMs}};
    }
  }
  return {training,choose};
}
