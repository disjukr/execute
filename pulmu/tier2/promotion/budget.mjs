// SPDX-License-Identifier: MIT
import { pulmuPassRequest } from "../specialize/function-options.mjs";
import { transferCredit } from "../trace/demand.mjs";

// A shared callee can return to many callers. Its RET counter can
// have no winner even when a specific caller, destination and next
// block are all hot. Price the work conservatively using the weakest
// of the three. No target or successor is added to the worker input.
function continuationShare(roots,rows,visits,callee) {
  const [head,to]=roots;
  const first=rows.get(head);
  if (!callee || roots.length<3 || !(first?.word & (1<<28)) || !first.size ||
      first.visits<visits || !(rows.get(to)?.visits>=visits)) return 0;
  for (const site of roots) {
    if (site===head || site===to) continue;
    // A near CALL consumes at least five bytes. Reject unrelated
    // labels before touching the code window. PE32 wraps after EIP.
    const distance=Number(site-head)>>>0;
    if (distance<first.size+4 || distance>first.size*15) continue;
    const count=rows.get(site)?.visits;
    if (count*4>=visits && callee(site)===to) return Math.min(1,count/visits);
  }
  return 0;
}

// All rates below are ns per completed crossing (per iteration for
// a single-entry loop). Only the worker can prove a transformation.
// These priors rank a bounded set of jobs, never relax a guard.
export class PassDemand {
  #costs = new Map();
  #link = 0.1;

  // Estimate *additional* preparation and work lost to delivery.
  // A worker with no competing subscribers can overlap the guest.
  // Its CPU time stays in the scheduler's cost, not in elapsed cost.
  #price(budget,blocks,depth,interval,visits) {
    const level=Math.ceil(Math.log2(blocks)), key=budget+"/"+level;
    const cost=this.#costs.get(key);
    const unit=0.233*Math.sqrt(blocks);
    const factor=budget==="extended" ? 2 : budget==="path" ? 1 : 1.5;
    const workerMs=cost?.workerMs ?? unit*factor;
    const queueMs=(cost?.queueMs ?? unit)*depth;
    const contended=depth/(depth+1);
    const passed=interval>0 ? Math.ceil((workerMs+queueMs)*1e6/interval) :
      Math.ceil(cost?.spent ?? 0);
    const horizon=Math.min(262144,3*visits);
    const left=Math.max(0,horizon-passed);
    return {key,workerMs,queueMs,contended,horizon,left,depth,
      costMs:this.#link+workerMs*contended,linkMs:this.#link};
  }

  // Only the transfer from the observed public entry is guaranteed to
  // have crossed a dispatch boundary. Discount a prefix that can leave
  // before CALL. A second credit needs a live continuation or a strong
  // RET vote. Neither observation proves a target for code generation.
  call({entries,visits,continuation=0,matching=0,blocks,depth=0,interval=0}) {
    if (!(entries>=visits && visits>=4096 && blocks>0)) return;
    const hit=visits/entries;
    const resume=Math.min(1,Math.max(continuation,matching)/visits);
    const base=transferCredit(23*(1+resume),interval);
    const extra=hit*base-(1-hit)*23;
    if (!(extra>0)) return;
    const price=this.#price("call",Math.min(128,blocks),depth,interval,entries);
    const savedMs=price.left*extra*1e-6;
    if (!(savedMs>price.costMs)) return;
    return {...price,call:true,visits,entries,hit,resume,interval,base,extra,
      forecast:{savedMs,costMs:price.workerMs+price.linkMs}};
  }

  // One live root must pay for the entire module. Several dispatch
  // labels can observe the very same CALL. Never sum their forecasts.
  callDelivery(plan,result,spent,analysisMs=0) {
    if (!plan?.call) return;
    const quote=this.delivery(plan,result,spent,analysisMs);
    if (!quote) return;
    const savedMs=quote.left*quote.extra*1e-6;
    const costMs=quote.setupMs+result.wasmBytes*1e-6;
    if (savedMs>costMs) return {...quote,savedMs,costMs};
  }

  // An independent return never removes a dispatch to the caller.
  // Price only computation and checks on the hot entry itself. Count
  // distinct, live returns even when their caller votes cancel.
  independent(head,rows,depth,prior) {
    const {live:visits,size,word,branch,owner}=head;
    const checks=word>>>20&15;
    if (visits<4096 || !branch || !checks || !(word&0x10000000) ||
        word&0x20000000 || prior && prior.budget==="function" &&
        prior.reason!=="trial" && visits<2*prior.visits) return;
    let returns=0,work=0,blocks=0;
    for (const row of rows.values()) {
      if (row.owner!==owner || (row.pc&-4096n)!==(head.pc&-4096n) || !row.live) continue;
      ++blocks;
      if (row.ret) {
        ++returns;
        work+=row.live;
      }
    }
    if (returns<2 || work<visits/2) return;
    const plan=pulmuPassRequest({longMode:false,independent:true,visits});
    const price=this.#price(plan.budget,Math.min(blocks,20),depth,0,visits);
    const extra=4*checks+Math.min(32,size)-4;
    const savedMs=extra*price.left*1e-6;
    if (!(savedMs>price.costMs)) return;
    return {...price,visits,base:0,extra,returns,checks,passPlan:plan,
      forecast:{savedMs,costMs:price.linkMs+price.workerMs}};
  }

  // Examine at most the selected labels, never cold blocks from an
  // unrelated function in the same module. A RET vote is a clue about
  // useful work inside an existing Tier 1 graph, not a free dispatch.
  choose({longMode,callLoop,internal,path,loop,visits,interval=0,depth=0,
          rows,roots,incumbent=0,prior,callee}) {
    const request=pulmuPassRequest({longMode,callLoop,hotPath:!!path,loopBody:!!loop,visits});
    if (!request || !roots.length) return;
    const blocks=Math.min(32,roots.length);
    const selected=loop ? undefined : new Set(roots);
    let returns=0, checks=0, weight=0;
    if (loop) {
      checks=loop.advice[0]>>>20&15;
      weight=loop.size;
    } else for (const pc of selected) {
      const row=rows.get(pc);
      if (!row || row.visits*4<visits) continue;
      const share=Math.min(1,row.visits/visits);
      if (row.target!==undefined && selected.has(row.target)) ++returns;
      checks+=(row.word>>>20&15)*share;
      weight+=row.size*share;
    }
    const hit=loop ? Math.min(1,loop.taken/loop.visits) : path?.hit ?? 1;
    const base=loop || internal ? 0 : path ?
      path.forecast.savedMs*1e6/path.remaining : transferCredit(23,interval);
    // Reconsider after a substantially longer run. A branch change
    // or a different graph invalidates prior at the nomination site.
    // A missed proof or a losing pass can still leave the ordinary
    // path profitable. A failing ordinary path gets no such retry.
    const adverse=prior && visits<2*prior.visits &&
      ["guard","split","slower","prefix"].includes(prior.reason);
    const pricing=budget=>this.#price(budget,blocks,depth,interval,visits);
    const ordinary=pricing("path");
    const additional=(budget,raw)=>{
      if (adverse && prior.budget===budget) return;
      const price=pricing(budget);
      // Discount uncertain arms and pay one guard plus the possible
      // return to a baseline. Never spend the entire timed interval.
      const room=interval>0 ? Math.max(0,interval/4-base) : Infinity;
      const extra=Math.min(room,hit*(raw-4)-(1-hit)*23);
      if (!(extra>0)) return;
      const marginalMs=(extra*price.left-Math.max(0,base-incumbent)*
        Math.max(0,ordinary.left-price.left))*1e-6;
      const setupMs=loop || internal ? price.costMs : Math.max(0,price.costMs-ordinary.costMs);
      if (marginalMs>setupMs) return {price,extra,budget};
    };
    // Compare one compatible dependency chain against the cheapest
    // region. Do not pay for exploring x87 cycles on ordinary edges.
    const share=!loop && !longMode && !callLoop && !returns && path ?
      continuationShare(roots,rows,visits,callee) : 0;
    let chosen;
    if (loop) chosen=additional("loop",4*checks+Math.min(32,weight));
    else if (!longMode && (callLoop || returns || share)) {
      const extended=returns>1 || roots.length>16 || !callLoop;
      const work=4*Math.min(24,Math.max(0,checks-(path?.checks ?? 0)))+
        Math.min(64,weight)+23*Math.min(3,returns);
      chosen=additional(extended?"extended":"bounded",share ? work*share : work);
    }
    if (!chosen && (loop || internal || (adverse && prior.applied==="path"))) return;
    const {price,extra,budget}=chosen ?? {price:ordinary,extra:0,budget:"path"};
    // A region and an optional pass are distinct decisions. A cheap
    // transformation cannot rescue a net loss against a live version.
    const savedMs=price.left*(base+extra-incumbent)*1e-6;
    if (!(savedMs>price.costMs)) return;
    const reason=loop ? "repeated-backedge" : internal ? "retained-call" :
      !chosen ? "transfer-only" : share ? "direct-continuation" : "weighted-return";
    const paid=prior?.budget===budget && prior.reason==="trial" &&
      prior.work>=8192 && prior.before>prior.after && prior.after>0 &&
      prior.netMs>0 && (prior.wins ?? 1)>(prior.losses ?? 0);
    return {...price,visits,interval,base,extra,incumbent,hit,checks,returns,
      passPlan:{...request,budget,reason},
      forecast:{savedMs,costMs:price.workerMs+price.linkMs,...(paid && {paid:true})}};
  }

  // Re-read completed work at delivery. The projection in choose()
  // must not debit either a second delay or an unproved pass.
  delivery(plan,{selection,compileMs,elapsed,queueMs,cache},spent,analysisMs=0) {
    const workerMs=cache ? 0 : compileMs ?? elapsed ?? plan.workerMs;
    if (!cache && workerMs>0 && Number.isFinite(workerMs)) {
      const old=this.#costs.get(plan.key);
      const mix=(before,now)=>before*0.75+now*0.25;
      this.#costs.set(plan.key,{
        workerMs:mix(plan.workerMs,Math.min(16,4*plan.workerMs,workerMs)),
        queueMs:mix(old?.queueMs ?? 0,Math.min(16,Math.max(0,queueMs ?? 0)/Math.max(1,plan.depth))),
        spent:mix(old?.spent ?? 0,spent>=0?Math.min(spent,plan.horizon):0),
      });
    }
    if ((!plan.call && !selection) || !(spent>=0) || spent>=plan.horizon) return;
    const extra=!plan.call && selection.applied==="path" ? 0 : plan.extra;
    const left=plan.horizon-spent, setupMs=analysisMs+plan.linkMs+workerMs*plan.contended;
    return {left,spent,extra,workerMs,setupMs,queueMs:queueMs ?? 0};
  }

  installed(ms) {
    if (ms>0 && Number.isFinite(ms)) this.#link=(7*this.#link+Math.min(1,ms))/8;
  }
}
