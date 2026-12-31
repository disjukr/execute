// SPDX-License-Identifier: MIT
// The pair sampler has already seen separate dispatcher entries. Bound
// nomination to one Tier 1 basic block. The only accepted site is the
// end of a direct relative call to this peer. The worker decodes every
// instruction and must independently report the exact continuation.
// Refuse ambiguous bytes (e.g. E8 inside an immediate) before enqueueing.
export function directReturnSite(code,pc,size,target,wide) {
  if (!size || size>64) return;
  const begin=Number(pc&4095n);
  const end=Math.min(begin+15*size,code.length);
  const data=new DataView(code.buffer,code.byteOffset,code.length);
  const width=wide?64:32;
  let site;
  for(let at=begin+size-1; at+5<=end; ++at) {
    if (code[at]!==0xe8) continue;
    const next=BigInt.asUintN(width,pc+BigInt(at+5-begin));
    if (BigInt.asUintN(width,next+BigInt(data.getInt32(at+1,true)))!==target) continue;
    if (site!==undefined) return;
    site=next;
  }
  return site;
}

// A dispatcher crossing can start at a RET, traverse several blocks
// of this same baseline, and only then CALL the sampled peer. Keep the
// public entry and the actual site separate. A count ranks boundaries,
// never proves a target or the outcome of a branch.
export function observedCaller(code,root,target,rows,wide) {
  const page=root&-4096n;
  const owners=rows.filter(r=>(r.pc&-4096n)===page)
    .sort((a,b)=>Number(a.pc-b.pc));
  const first=owners.find(r=>r.pc===root);
  if (!first || first.visits<4096) return;
  let best;
  for (const [i,item] of owners.entries()) {
    const {pc,visits,size,branch,ret}=item;
    if (ret || branch || visits<4096 || !size || size>64) continue;
    const next=owners[i+1]?.pc;
    const end=next===undefined ? code.length : Number(next-page);
    const site=directReturnSite(code.subarray(0,end),pc,size,target,wide);
    if (site===undefined || site===target || (site&-4096n)!==page) continue;
    if (pc===root) return {...item,site};
    if (root===site || (target&-4096n)===page) continue;
    if (!best || visits>best.visits) best={...item,site};
  }
  if (!best || !first.size || first.size>64) return;
  const prefix=[best.pc];
  // Leave room for the continuation. Saturating the prefix budget
  // merely sends an unselected branch back to the common dispatcher.
  let left=128-first.size-best.size;
  for(const {pc,size,visits} of owners.sort((a,b)=>b.visits-a.visits)) {
    if (prefix.length>=32) break;
    if (pc===root || pc===best.pc || pc===best.site || !size || size>left || visits<4096) continue;
    prefix.push(pc);
    left-=size;
  }
  return {...best,pc:root,visits:Math.min(first.visits,best.visits),prefix};
}

// A common virtual method can return to so many callers that no
// single address wins the RET vote. Use a hot adjacent block from the
// same baseline, but only with a unique possible FF /2 ending there.
// This is a scheduling hint. The worker must decode the entire sender,
// including prefixes and instruction boundaries, before installation.
function indirectSuffix(code,first,end) {
  if(!code || end>code.length)return false;
  let found=false;
  for(let at=Math.max(first,end-7);at<=end-2;at++) {
    if(code[at]!==0xff)continue;
    const modrm=code[at+1],mod=modrm>>>6,rm=modrm&7;
    if((modrm&56)!==16)continue;
    const sib=mod!==3 && rm===4;
    const base=sib?code[at+2]&7:rm;
    const disp=mod===1?1:mod===2 || (!mod && base===5)?4:0;
    if(at+2+Number(sib)+disp!==end)continue;
    if(found)return false;
    found=true;
  }
  return found;
}

// A stable dispatcher pair names the destination, but does not
// identify the instruction that got there. Prefer the peer's own
// RET votes. An ambiguous or weak vote still vetoes the nomination.
export function observedIndirectCaller(root,target,rows,returns,code) {
  const first=rows.find(r=>r.pc===root);
  if(!first?.writes || first.ret || first.branch || !first.size || first.size>64 ||
      first.visits<4096 || (target&-4096n)===(root&-4096n))return;
  const last=rows.reduce((end,{pc})=>pc>root && pc<end?pc:end,root+15n*BigInt(first.size));
  let site,matched=0;
  for(const {pc,count} of returns) {
    if(pc<root+BigInt(first.size)+1n || pc>last || (pc&-4096n)!==(root&-4096n))continue;
    if(site!==undefined && site!==pc)return;
    site=pc;
    matched+=count;
  }
  if(site===undefined) {
    const tail=rows.find(r=>r.pc===last);
    const page=root&-4096n;
    if(!tail || tail.visits<4096 || (last&-4096n)!==page ||
        !indirectSuffix(code,Number(root-page)+first.size-1,Number(last-page)))return;
    return {...first,site:last,visits:Math.min(first.visits,tail.visits),
      matched:0,indirect:true,sharedReturn:true};
  }
  if(matched<4096)return;
  return {...first,site,visits:Math.min(first.visits,matched),matched,indirect:true};
}

// A common prefix may already contain several public Tier 1 dispatch
// roots. Reserve at most four entries of that existing graph. Only a
// separate, observed crossing from each root may later bind its PC.
export function sharedCallPrefix(ranked,active) {
  const first=ranked[0];
  const primary=first.prefix ? first : ranked.find(r=>
    r.site===first.site && r.prefix?.[0]===first.pc);
  if (!primary) return;
  const {site,prefix,pc}=primary,via=prefix[0];
  const roots=new Set([pc,via]);
  // Prefer real simultaneous callers, then the hottest available
  // public entries. Do not enlarge the caller's decoding budget.
  for (const row of ranked) {
    if (roots.size===4) break;
    if (row.site===site && row.prefix?.[0]===via && prefix.includes(row.pc)) roots.add(row.pc);
  }
  for (const label of prefix) {
    if (roots.size===4) break;
    if (!roots.has(label) && active(label)) roots.add(label);
  }
  if (roots.size===2 && !active(via)) return;
  return {site,via,roots:[...roots],rest:prefix.filter(label=>!roots.has(label))};
}

export function sharedCallIndex(plan,row) {
  return plan && row.site===plan.site && (row.prefix?.[0]??row.pc)===plan.via
    ? plan.roots.indexOf(row.pc) : -1;
}

// A direct call can disappear from the dispatcher's crossing samples
// when a baseline already includes its continuation. Look for a real
// return vote inside that region. Its target names the continuation,
// not a second public binding. Only the callee can become a new head.
// Decoding and proving the closed cycle still belong to the compiler.
export function internalCall(rows,owner,callee,lookup,requiredSite) {
  if (!owner.edges || owner.joining || owner.rejectedPeer!==undefined) return;
  let best;
  for (const row of rows.values()) {
    const site=row.target;
    if (site===undefined || row.owner!==owner || row.visits<4096) continue;
    if (requiredSite!==undefined && site!==requiredSite) continue;
    const at=rows.get(site);
    if (at?.owner!==owner || at.visits<4096) continue;
    const head=callee(site);
    if (head===undefined || (head&-4096n)===(site&-4096n)) continue;
    const to=rows.get(head);
    if (to?.owner!==owner || to.visits<4096 || lookup(head)!==owner) continue;
    const votes=Math.min(row.visits,at.visits,to.visits);
    if (!best || votes>best.votes) best={head,site,votes};
  }
  return best;
}

// A seed can enter a callee whose return reaches a different
// baseline. Use only observed destinations as discovery hints. Bound
// both failed lookups and additional owners, including cyclic chains.
// Adding labels earns no extra credit for the original crossing.
export function expandTransfers(rows, first, second, collect, required, handoff) {
  const floor = Math.min(first.visits, second.visits) / 4;
  const tried = new Set();
  // The speculation budget covers guesses about future transfers.
  // Decoded dependencies have a separate bound of two missing labels
  // per attempt. Each lookup still requires a live, observed binding.
  // Never let speculative peers evict those labels from the request.
  let count = 0;
  if (required) for (const pc of required)
    if (!rows.has(pc) && collect(pc)) ++count;
  // A complete chain of stable Tier 1 dispatches can close a loop
  // beyond the speculative frontier. Follow only the live peers and
  // bound the walk by the region window limit. A break or an inner
  // cycle grants no additional owners to this pair.
  if (handoff && first.peer === second.pc && second.peer !== undefined) {
    const seen = new Set([first.pc, second.pc]);
    let pc = second.peer;
    while (pc !== undefined && !seen.has(pc) && seen.size < 8) {
      seen.add(pc);
      pc = handoff(pc);
    }
    if (pc === first.pc) for (const label of seen)
      if (!rows.has(label) && collect(label)) ++count;
  }
  while (count < 2 && tried.size < 8) {
    let best, votes = 0;
    for (const row of rows.values()) {
      if (row.visits < floor || row.visits <= votes) continue;
      for (const pc of [row.target, row.peer]) {
        if (pc === undefined || rows.has(pc) || tried.has(pc)) continue;
        best = pc;
        votes = row.visits;
        break;
      }
    }
    if (best === undefined) return;
    tried.add(best);
    if (collect(best)) ++count;
  }
}

// Preserve the original pair as a candidate when extra owners are
// explored. The stable sort keeps the two seeds first and preserves
// visit order within each set. Zero denotes an unextended proposal.
export function orderTransfers(selected, initial) {
  const home = row => initial.has(row.pc);
  const count = selected.filter(home).length;
  if (count === selected.length) return 0;
  selected.sort((a,b) => Number(home(b)) - Number(home(a)));
  return count;
}

// A request with an explicit boundary list needs even the cold
// interior labels in their original order. Extend it with measured
// transfers only. Do not rebase the first two owners or let an
// unrelated borrowed page evict an existing boundary.
export function extendBoundaries(roots, selected, evidence, required) {
  const labels=new Set(roots), pages=new Set(roots.map(pc=>pc&-4096n));
  if (required?.size) {
    // A callee may return through a colder conditional successor.
    // Include observed interior labels of a requested owner even
    // below the nomination threshold. Preserve the original pair.
    const owners=new Set(), ordered=new Set();
    for (const pc of required) {
      const row=evidence.get(pc);
      if (row && !labels.has(pc)) {
        ordered.add(row);
        owners.add(row.owner);
      }
    }
    if (owners.size) {
      for (const row of selected) ordered.add(row);
      for (const row of evidence.values())
        if (!labels.has(row.pc) && owners.has(row.owner)) ordered.add(row);
      selected=[...ordered];
    }
  }
  const rows=selected.filter(({pc})=>{
    if (labels.has(pc)) return true;
    const base=pc&-4096n;
    if (labels.size>=128 || (pages.size>=8 && !pages.has(base))) return false;
    pages.add(base);
    labels.add(pc);
    return true;
  });
  return {roots:[...labels], rows, pairCount:labels.size>roots.length ? roots.length : 0};
}

// A sample covers the whole cycle. The same interval may appear in
// both directions, so never add estimates for its endpoints. Budget
// one tenth of measured time, as in Trial.price, and limit the effect
// of expensive unrelated work. A debit always applies in full.
export function transferCredit(structural, interval) {
  if (!(structural>0 && interval>0 && Number.isFinite(interval))) return structural;
  // A hard cap would give a prefix and a more complete loop the
  // same credit, ruling out even a profitable replacement.
  const limit=3*structural;
  return limit/(1+limit/(interval*0.1));
}

// A stable external transfer connects two compiled graphs. Project
// only a bounded number of repeat crossings, since an inner loop can
// give either endpoint many more visits than the transfer itself.
export class TransferDemand {
  #unit = 0.233;
  #penalty = 0;
  #delay = 0;
  #link = 0.1;

  forecast(first, second, rows) {
    const crossings = Math.min(first.visits, second.visits);
    if (!crossings) return;
    const hot = rows.filter(row => row !== first && row !== second &&
      row.visits * 100 >= crossings * 18).sort((a, b) => b.visits - a.visits);
    const selected = [first, second, ...hot.slice(0, 22)];
    const expected = Math.min(crossings * 3, 131072);
    // Discount the uncertain arm of each conditional. Both visit
    // counts and branch votes describe completed blocks only.
    let exits = 0;
    for (const {branch, visits} of selected) if (branch) {
      const taken = branch - visits;
      exits += Math.min(taken, visits - taken) / visits;
    }
    const savedMs = expected * (23 - 6 * Math.min(1, exits)) * 1e-6;
    const costMs = this.#unit * Math.sqrt(selected.length) + this.#penalty;
    this.#penalty *= 0.875;
    if (savedMs > costMs) return {selected, forecast:{costMs, savedMs}};
  }

  // A stable sampled handoff gives endpoints, not the path. Keep a
  // bounded set of observed labels for the decoder to follow. A busy
  // unrelated inner loop must neither vote for the handoff nor hide
  // its branch direction by saturating the compact counters.
  path(first, second, rows, slots, interval=0, provisional=false) {
    const crossings = Math.min(first.visits, second.visits);
    if (crossings < 4096) return;
    const hot = rows.filter(row => row !== first && row !== second && row.visits * 4 >= crossings)
      .sort((a, b) => b.visits - a.visits);
    const selected = [first, second, ...hot.slice(0, 126)];
    // Value one eliminated dispatch. Discount for guard returns and
    // avoid crediting more checks or frame transfers than either end
    // could save. The compiler still proves each elimination separately.
    const bias = row => row.branch ? Math.max(row.branch-row.visits,2*row.visits-row.branch)/row.visits : 1;
    const hit = bias(first) * bias(second);
    const checks = Math.min(2, first.word >>> 20 & 15, second.word >>> 20 & 15);
    slots = Math.min(16,slots);
    const boundary = transferCredit(23 + slots + 4*checks,interval);
    const remaining = Math.min(262144,crossings*3);
    const savedMs = remaining * (hit*boundary - (1-hit)*23) * 1e-6;
    // At most 32 reachable blocks are emitted. Time during which the
    // old body stayed live reduces the horizon for recouping this cost.
    const blocks = Math.min(32,selected.length);
    const penalty = this.#penalty + this.#delay;
    const costMs = this.#unit * Math.sqrt(blocks) + penalty;
    this.#penalty *= 0.875;
    this.#delay *= 0.875;
    // The private selector prices the whole region and the available
    // extra passes together. Preserve the ordinary admission rule.
    if (provisional || savedMs>costMs)
      return {selected, blocks, hit, remaining, slots, checks, penalty, interval, forecast:{costMs,savedMs}};
  }

  // Reprice the actual prologue and epilogue before changing the
  // binding. The driver can keep executing both baselines while the
  // job is queued. Do not spend that part of the forecast twice.
  install(plan, before, after, compileMs, spent) {
    if (!after || !Number.isFinite(before) || !(spent>=0)) return false;
    const remaining = Math.max(0,plan.remaining-spent);
    const slots = Math.min(plan.slots,before-after.frameInputs-after.frameOutputs);
    const credit = plan.hit*transferCredit(23+slots+4*plan.checks,plan.interval) - (1-plan.hit)*23;
    const savedMs = remaining * credit * 1e-6;
    const costMs = compileMs === undefined ? plan.forecast.costMs : compileMs + this.#link + plan.penalty;
    return savedMs > costMs;
  }

  linkCost() { return this.#link; }

  settle(compileMs, installMs, elapsed, count) {
    this.complete(compileMs, installMs, count);
    if (installMs>0 && Number.isFinite(installMs)) this.#link = (this.#link*7 + Math.min(1,installMs))/8;
    const delay = Math.max(0,elapsed-(compileMs||0)-installMs);
    this.#delay = this.#delay*0.875 + Math.min(4,delay)*0.125;
  }

  // Keep queue delay out of the price. Cap the influence of one
  // cold start or preemption on the next pair's admission decision.
  complete(compileMs, installMs, count) {
    if (compileMs > 0 && Number.isFinite(compileMs)) {
      const unit = (compileMs + installMs) / Math.sqrt(count);
      this.#unit = (this.#unit * 7 + Math.min(unit, 0.6)) / 8;
    }
  }

  recover(ms = this.#unit) {
    this.#penalty = Math.min(2, this.#penalty + ms);
  }
}
