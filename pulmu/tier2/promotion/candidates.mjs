// SPDX-License-Identifier: MIT
import { transferCredit } from "../trace/demand.mjs";
// Public ownership and private execution are separate. A private entry
// keeps the exact baseline binding (including its observer) for as long
// as this code snapshot lives. Never walk a chain of old versions.
export function pathSource(entry) {
  return entry?.proposal?.source ?? entry;
}

// An optimized entry publishes only its head. The compiler's private
// section describes the actual blocks, not the potentially much larger
// set of input labels. Indices refer to this request, never to addresses
// in a different instance. None of these facts authorize execution.
export function pathShape(module, roots) {
  const sections=WebAssembly.Module.customSections(module,"pulmu:path");
  if (sections.length!==1) return;
  const data=new Uint8Array(sections[0]);
  if (data.length<12 || data.length>642 || data.length%5!==2 || data[0]!==1) return;
  const spine=data[1]&127, closed=!!(data[1]&128), blocks=[], labels=new Set();
  if (spine>(data.length-2)/5 || (!spine && !closed)) return;
  for (let i=2;i<data.length;i+=5) {
    const pc=roots[data[i]], steps=data[i+1]+((data[i+2]&1)<<8);
    const next=data[i+3]===255 ? undefined : roots[data[i+3]];
    const arm=data[i+4];
    if (arm>2 || arm && next===undefined) return;
    if (pc===undefined || !steps || labels.has(pc) || (next===undefined && data[i+3]!==255)) return;
    labels.add(pc);
    blocks.push({pc,steps,checks:data[i+2]>>>1,next,arm});
  }
  if (blocks.some(b=>b.next!==undefined && !labels.has(b.next))) return;
  return {head:blocks[0].pc,blocks,labels,closed,spine};
}

// A stable transfer through an interior label can reveal another
// owner, too. Subscribe only the seeds that used that label. Keep
// addresses and bounded votes, never the old executable modules.
export class PathCandidates {
  #records=new Set();
  #byPC=new Map();
  #pending=new Set();
  #changed=new Set();
  #waiting=new Map();

  #track(seed,labels) {
    if (seed.labels) for (const pc of seed.labels) {
      if (labels?.has(pc)) continue;
      const peers=this.#byPC.get(pc);
      peers.delete(seed);
      if (!peers.size) this.#byPC.delete(pc);
    }
    if (labels) for (const pc of labels) {
      if (seed.labels?.has(pc)) continue;
      if (!this.#byPC.has(pc)) this.#byPC.set(pc,new Set());
      this.#byPC.get(pc).add(seed);
    }
    seed.labels=labels;
  }

  #remove(seed) {
    this.#records.delete(seed);
    this.#waiting.delete(seed);
    this.#changed.delete(seed);
    this.#track(seed);
  }

  forget(base) {
    for (const seed of this.#records) {
      if (seed.waitingFor?.some(pc=>(pc&-4096n)===base)) {
        this.#remove(seed);
        continue;
      }
      for (const pc of seed.labels) if ((pc&-4096n)===base) {
        this.#remove(seed);
        break;
      }
    }
  }

  // A stable edge is emitted once. When a Tier 1 join is consuming
  // either owner, keep the addresses until the join settles.
  #find(a,b) {
    const prior=this.#byPC.get(a);
    if (prior) for (const seed of prior)
      if ((seed.a===a && seed.b===b) || (seed.a===b && seed.b===a)) return seed;
  }

  // Resolve a missing direct transfer against this CPU's live public
  // labels. Do not carry a worker, code snapshot or entry across jobs.
  required(a,b) {
    return this.#find(a,b)?.required;
  }

  // A worker can publish a loop at a label only reached internally
  // by another Tier 1. Its other public entries remain live. Resample
  // at most one reciprocal pair on the same two owners. The token
  // carries no reference to a retired module or its observation table.
  checkCoverage(proposal,lookup,active) {
    const {shape,source,a,b}=proposal;
    if (proposal.coverage || !shape.closed || shape.spine || !source ||
        lookup(shape.head)?.proposal!==proposal) return;
    const peer=shape.head===a?b:shape.head===b?a:undefined;
    if (peer===undefined || !shape.labels.has(peer)) return;
    const right=lookup(peer);
    if (right?.tier!==1 || right===source || !right.observer || right.rejectedPeer!==undefined) return;
    for (const pc of shape.labels) {
      if (pc===shape.head || pc===peer || lookup(pc)!==source) continue;
      const seed=this.#find(pc,peer);
      if (seed && (seed.review || seed.attempts>=8 || seed.need)) continue;
      if (!active(pc,peer,true)) continue;
      const token={};
      proposal.coverage=token;
      const owner=right.coverageOwner ??= {};
      this.watch(pc,peer).review={pc,head:shape.head,owner,token};
      return true;
    }
  }

  // Only a fresh dispatcher nomination may reopen the same extent.
  // Keep attempts, missing callees and the normal delivery price. A
  // pending job still occupies its slot and never races a duplicate.
  reviewCoverage(a,b,lookup,active) {
    const seed=this.#find(a,b);
    if (!seed?.review || seed.review.pc!==a || seed.review.used) return;
    const review=seed.review;
    review.used=true;
    const proposal=lookup(review.head)?.proposal;
    if (proposal?.coverage!==review.token || lookup(a)!==proposal.source ||
        lookup(b)?.coverageOwner!==review.owner || seed.need || seed.attempts>=8 ||
        !active(a,b,false)) return;
    for (const job of this.#pending) if (job.seed===seed) return;
    seed.extent=0;
    return true;
  }

  watch(a,b) {
    const existing=this.#find(a,b);
    if (existing) return existing;
    if (this.#records.size>=64) {
      // Every pending request must still be reachable by its seed.
      const busy=new Set(Array.from(this.#pending,job=>job.seed));
      for (const old of this.#records) if (!busy.has(old)) {
        this.#remove(old);
        break;
      }
    }
    const seed={a,b,extent:0,attempts:0,crossings:0,branches:new Map()};
    this.#records.add(seed);
    this.#track(seed,new Set([a,b]));
    return seed;
  }

  watches(blocks) {
    return blocks.some(pc=>this.#byPC.has(pc));
  }

  // The worker decoded valid bytes but its original owners changed.
  // Permit the same extent again only for the latest such request.
  // A growing job, eviction and invalidation supersede this result.
  stale({seed,attempt}) {
    if (this.#records.has(seed) && seed.attempts===attempt && attempt<8) {
      seed.extent=0;
      this.#changed.add(seed);
    }
  }

  // Keep overlapping worker jobs bounded. The same transfer may
  // grow while its earlier translation is still running.
  start(a,b,one,two,extent,crossings,rows,roots) {
    const seed=this.watch(a,b);
    if (seed.attempts>=8) return;
    // Only a label requested by the latest failed selection can
    // justify a smaller input. A mandatory missing callee is not
    // supplied by growing a disconnected arm of either owner.
    // Do not alternate between two borrowed sets each lacking
    // one of the required callees. A join can free a place later.
    if (seed.callees) for (const pc of seed.callees) if (!roots?.includes(pc)) return;
    const resolved=seed.need && roots && seed.need.every(pc=>roots.includes(pc));
    if (!resolved && (seed.extent>extent ||
        (seed.extent===extent && (!roots || roots.every(pc=>seed.labels.has(pc)))))) return;
    // A different pair can use the same two owners. Losing its one
    // nomination here would make selection depend on worker latency.
    // Remember only the seed until a place opens up. The next attempt
    // re-reads the owners, live counters and actual code generation.
    this.#changed.delete(seed);
    this.#waiting.delete(seed);
    // The private continuation can share its owner with the head.
    // Remember the anchor address alone while another job is busy.
    seed.internal=one===two ? a : undefined;
    seed.waitingFor=roots;
    let concurrent=0;
    for (const job of this.#pending) {
      if (job.seed===seed) {
        if (++concurrent>=2) {
          this.#waiting.set(seed,seed);
          return;
        }
      } else if (job.one===one || job.one===two || job.two===one || job.two===two ||
          (roots && job.labels?.size===roots.length && roots.every(pc=>job.labels.has(pc)))) {
        // A different rotation can nominate the same loop through
        // disjoint seed owners. Wait for the actual path descriptor.
        // A rejected job or partial spine leaves this request live.
        this.#waiting.set(seed,job.seed);
        return;
      }
    }
    if (this.#pending.size>=16) {
      this.#waiting.set(seed,null);
      return;
    }
    seed.waitingFor=undefined;
    seed.need=undefined;
    if (seed.required) for (const pc of seed.required)
      if (!roots?.includes(pc)) seed.required.delete(pc);
    if (roots) this.#track(seed,new Set(roots));
    seed.crossings=Math.max(seed.crossings,crossings);
    // A baseline join may reset its counters just as a second arm
    // becomes available. Keep a bounded probability, not old readers.
    if (rows) for (const {pc,branch,visits} of rows.values()) {
      if (!branch || visits<4 || (seed.branches.size>=128 && !seed.branches.has(pc))) continue;
      seed.branches.set(pc,(branch-visits)/visits);
    }
    seed.extent=Math.max(extent,seed.extent);
    ++seed.attempts;
    const job={seed,one,two,extent,attempt:seed.attempts,labels:roots && seed.labels};
    this.#pending.add(job);
    return job;
  }

  finish(job,missing,waitingForLabels=false) {
    if (!this.#pending.delete(job)) return;
    const {seed,attempt}=job;
    if (missing?.length && missing.length<=2 && this.#records.has(seed) &&
        seed.attempts===attempt && attempt<8 &&
        missing.every(pc=>!seed.labels.has(pc))) {
      seed.need=missing;
      if (waitingForLabels) for (const pc of missing) (seed.callees??=new Set()).add(pc);
      seed.required=new Set([...(seed.callees??[]),...missing,...(seed.required??[])]);
      this.#track(seed,new Set([...seed.labels,...missing]));
      this.#changed.add(seed);
    }
    for (const [seed,blocked] of this.#waiting) if (blocked===null || blocked===job.seed) {
      this.#waiting.delete(seed);
      this.#changed.add(seed);
    }
  }

  // A job can incorporate more than the two observed endpoints. A
  // first attempt waiting for that exact crossing is now redundant.
  covered(ends,labels) {
    for (const [pc,to] of ends) {
      const group=this.#byPC.get(pc);
      if (group) for (const seed of group)
        if (!seed.attempts && ((seed.a===pc && seed.b===to) || (seed.b===pc && seed.a===to)) &&
            seed.waitingFor?.every(label=>labels.has(label))) this.#remove(seed);
    }
  }

  get changed() { return this.#changed.size>0; }

  observed(pc) {
    const rows=this.#byPC.get(pc);
    if (rows) for (const seed of rows) if (seed.attempts<8) this.#changed.add(seed);
  }

  joined(blocks) {
    for (const pc of blocks) this.observed(pc);
  }

  refresh(lookup,submit) {
    if (!this.#changed.size) return;
    const changed=this.#changed;
    this.#changed=new Set();
    for (const seed of changed) {
      if (!this.#records.has(seed)) continue;
      const {a,b}=seed;
      if (seed.internal!==undefined) {
        const head=seed.internal, site=head===a?b:a;
        const owner=lookup(head);
        if (owner?.tier===1 && owner.observer && owner.edges && owner.rejectedPeer===undefined &&
            owner.blocks?.includes(head) && owner.blocks.includes(site))
          submit(head,site,owner,owner);
        continue;
      }
      const one=pathSource(lookup(a)),two=pathSource(lookup(b));
      if (!one?.observer || !two?.observer || one===two || one.run===two.run ||
          !one.blocks || !two.blocks || one.rejectedPeer!==undefined || two.rejectedPeer!==undefined) continue;
      submit(a,b,one,two);
    }
  }
}

// Compare both versions over the same future crossings. A fused pair
// of existing labels inside a single Tier 1 body saves no dispatch.
// Each observed cross-body transition can contribute at most once.
export function pricePath(shape,lookup,layout,a,b,hit=1,branches,interval=0) {
  const ends=new Map(), active=new Set();
  let checks=0, recoveries=0;
  const include=(pc,to)=>{
    const left=pathSource(lookup(pc)), right=pathSource(lookup(to));
    if (!left || !right || left.run===right.run || ends.has(pc)) return;
    ends.set(pc,to);
  };
  for (const block of shape.blocks) {
    const prior=lookup(block.pc)?.proposal;
    if (prior) active.add(prior);
    if (block.next!==undefined) include(block.pc,block.next);
    checks+=block.checks;
    if (block.arm) {
      const taken=branches?.get(block.pc);
      if (taken>=0 && taken<=1) recoveries+=block.arm===1?taken:1-taken;
    }
  }
  if (!shape.spine) {
    // A checked component has no single preferred arm. Count only
    // the stable handoff, never infer a second one in reverse.
    include(a,b);
    if (pathSource(lookup(b))?.handoffs?.get(b)===a) include(b,a);
  }
  const first=pathSource(lookup(a))?.observer,second=pathSource(lookup(b))?.observer;
  const before=first && second ? first.inputs+first.outputs+second.inputs+second.outputs : 0;
  // Growing a loop can also grow the prologue. Cap the credit but
  // keep the full debit for newly live values.
  const slots=Math.min(16,before-layout.frameInputs-layout.frameOutputs);
  const saved=23*(ends.size+Math.min(1,recoveries))+slots+4*Math.min(2,checks,ends.size);
  // Multiple interior edges share this window. Price the union once.
  const gain=hit*transferCredit(saved,interval)-(1-hit)*23;
  return {shape,ends,gain,active,a,b,interval};
}

// A rotated loop can run through the other head without ever dispatching
// to its installed body. Count guest steps in omitted blocks, not labels.
export function bypassedSteps(old,next) {
  if (old.head===next.head || !old.closed || !next.closed ||
      !old.labels.has(next.head) || !next.labels.has(old.head)) return;
  let total=0, omitted=0;
  for (const {pc,steps} of old.blocks) {
    total+=steps;
    if (!next.labels.has(pc)) omitted+=steps;
  }
  if (omitted) return {total,omitted};
}

// Only the part of the new pass that was not already running earns
// extra credit. The public head of a closed loop can remain live even
// when the new rotation now executes some of its blocks privately.
// Use the smaller estimate for the common instruction prefixes. Never
// debit an unrelated pass or assume that a planned pass was applied.
export function rotationCost(old,next) {
  const lost=bypassedSteps(old.shape,next.shape);
  if (!lost) return;
  const cost={...lost,bypassNs:old.gain*lost.omitted/lost.total};
  const pass=old.selection?.applied;
  if (!pass || pass!==next.selection?.applied || !(old.extra>0 && next.extra>0)) return cost;
  const counts=new Map(old.shape.blocks.map(b=>[b.pc,b.steps]));
  let common=0,total=0;
  for (const {pc,steps} of next.shape.blocks) {
    common+=Math.min(steps,counts.get(pc) ?? 0);
    total+=steps;
  }
  if (common) {
    cost.common=common;
    cost.overlapNs=Math.min(old.extra*common/lost.total,next.extra*common/total);
  }
  return cost;
}

// A new head can subsume an already installed prefix at the other
// end of the crossing. Keep unrelated branches and other loops intact.
// Lowering cost, lost work during delivery, expected exits, and growth
// of the resident code all charge the challenger, never the incumbent.
export function replacePath(quote,remaining,setupMs,bytes) {
  const displaced=[];
  let gain=quote.gain, bypass=0;
  for (const old of quote.active) {
    const same=old.shape.head===quote.shape.head;
    const pair=(quote.a===old.a && quote.b===old.b) || (quote.a===old.b && quote.b===old.a);
    const covered=old.ends.size && [...old.ends].every(([pc,to])=>quote.ends.get(pc)===to);
    if (!same && !covered && !pair) {
      if (old.shape.closed && quote.ends.size && [...quote.ends].every(([pc,to])=>old.ends.get(pc)===to))
        return;
      // Several rotations can describe the same work. Debit the
      // largest lost share even though its public binding survives.
      const cost=quote.priced && rotationCost(old,quote);
      if (cost) bypass=Math.max(bypass,cost.bypassNs+(cost.overlapNs ?? 0));
      continue;
    }
    if (old.shape.closed && !quote.shape.closed) return;
    if (old.replaced || !(quote.gain>old.gain)) return;
    gain-=old.gain;
    displaced.push(old);
  }
  if (displaced.length || quote.interval>0 || quote.priced) {
    const savedMs=remaining*(gain-bypass)*1e-6;
    // A second copy of an equal-size body costs no extra residency.
    const growth=Math.max(0,bytes-displaced.reduce((n,x)=>n+x.bytes,0));
    if (!(savedMs>setupMs+growth*1e-6)) return;
  }
  return displaced;
}
