// SPDX-License-Identifier: MIT
// Reproduce a sampled return across two owners. Keep the complete
// baseline page and the first block at its caller. A call ends at RET,
// so the measured budget never includes any caller instructions.
import {VERSIONED_LOCKS} from "../runtime/js/compiler.mjs";
import {importLimit} from "./call-loop.mjs";
import {packTransfer} from "../runtime/js/paged.mjs";
import {pathShape} from "../tier3/promotion/candidates.mjs";
import {fetchWindow} from "./interval.mjs";

const page=pc=>pc&-4096n;

function check(ok,message) {
  if (!ok) throw Error(message);
}

// Do not invent branch probabilities from the invocation lengths. Use
// final counters as a reproducible input, not as a snapshot at install.
export function leafEvidence(profile,head,site) {
  check(Array.isArray(profile?.entries) && page(head)!==page(site),"Expected a cross-page leaf profile");
  const rows=profile.entries.filter(e=>(e?.tier==="tier1" || e?.tier===1) && e.bodyId!=null);
  const best=(pc,thread)=>rows.filter(e=>String(e.pc)===String(pc) &&
    (thread===undefined || e.thread===thread)).sort((a,b)=>Number(b.calls)-Number(a.calls))[0];
  const owner=best(head);
  check(owner && owner.thread!=null && Number.isInteger(owner.links) && owner.links>0 &&
    owner.links<128,"Missing the original Tier 1 leaf");
  const peer=best(site,owner.thread);
  check(peer && owner.bodyId!==peer.bodyId,"Missing the Tier 1 caller on the same thread");
  function votes(body,pc) {
    const source=rows.filter(e=>e.bodyId===body.bodyId && e.thread===body.thread &&
      page(BigInt(e.pc))===page(pc) && Array.isArray(e.blockCounts));
    const records=source.flatMap(e=>e.blockCounts).filter(a=>Array.isArray(a) &&
      a[0]===Number(pc&4095n));
    check(records.length===1,"Missing or ambiguous leaf counter at "+pc.toString(16));
    const [offset,size,visits,taken]=records[0];
    check(records[0].length===4 && records[0].every(Number.isSafeInteger) && size>=1 && size<=511 &&
      visits>=0 && visits<=0xffffffff && taken>=-1 && taken<=visits,"Invalid leaf counter");
    return {offset,size,visits,taken};
  }
  const entries=rows.filter(e=>e.bodyId===owner.bodyId && e.thread===owner.thread)
    .sort((a,b)=>a.linkIndex-b.linkIndex);
  check(entries.length===owner.links && entries.every((e,i)=>e.linkIndex===i &&
    page(BigInt(e.pc))===page(head)) && new Set(entries.map(e=>String(e.pc))).size===entries.length,
    "Incomplete or multi-page leaf owner");
  const counts=entries.map(e=>votes(owner,BigInt(e.pc)));
  const caller=votes(peer,site);
  check(caller.visits && counts.some(r=>r.offset===Number(head&4095n) && r.visits),
    "Missing sampled handoff");
  return {counts,caller,bodyBytes:owner.bodyBytes,headKey:owner.pageKey,siteKey:peer.pageKey};
}

export function leafRequest(evidence,part,wide,maximum,head,site) {
  const {counts,caller,headKey,siteKey}=evidence;
  const base=page(head), offset=Number(head-base);
  const rows=[counts.find(r=>r.offset===offset),caller,...counts.filter(r=>r.offset!==offset && r.visits)];
  const scale=Math.max(1,...rows.map(r=>r.visits/16383));
  const chunks=[base,page(site)].map((at,i)=>{
    const bytes=fetchWindow(part,at),key=i?siteKey:headKey;
    check(bytes && part.map.get(at).immutable && (bytes.length===4096 || part.map.get(at+4096n).immutable),
      "Expected two immutable leaf windows");
    // A trace is only a hint. A page key mismatch even before decoding
    // is evidence that these observations belong to a different image.
    check(importLimit(bytes,wide,maximum,key)===maximum,"Incompatible leaf import limits");
    return bytes;
  });
  const roots=rows.map((r,i)=>i===1?site:base+BigInt(r.offset));
  const entries=counts.map(r=>r.offset);
  return {roots,baseline:{entries,hints:Uint32Array.from(entries),advice:"returns"},
    path:{entries:roots.map(pc=>pc-base),bytes:Buffer.concat(chunks),hotPath:true,edges:[],
      windows:chunks.map(({length},i)=>({length,delta:i?page(site)-base:0n})),atomicEpoch:true,
      weights:BigUint64Array.from(rows,(r,i)=>packTransfer(i,r.size,r.visits,
        r.taken<0?0:r.visits+r.taken,scale)),
      advice:Uint32Array.from(rows,(r,i)=>i+r.size*4096)}};
}

// Count exactly how far this private path should run on each call.
// It may leave at one checked edge to the original page's Tier 1. No
// other caller, new compilation or Tier 0 repair is part of the timing.
export function leafUsage(module,roots,part,ranges,site,prefixes) {
  const path=pathShape(module,roots);
  check(path && path.head===roots[0] && !path.closed && path.labels.has(site),
    "Expected an open path with the sampled caller");
  // The comparison includes the original open trace. It checks its
  // entire spine's budget, including the observed caller after RET.
  // A separately proved whole function runs before that check and
  // charges only the chosen arm. The audit checks each actual handoff.
  const minimum=path.blocks.slice(0,path.spine).reduce((n,b)=>n+b.steps,0);
  check(prefixes || ranges.every(w=>w.end-w.entry>=minimum),
    "Invocation shorter than the sampled path budget ("+minimum+")");
  const sizes=new Map(path.blocks.map(b=>[b.pc,b.steps]));
  const exits=new Set();
  let retired=0,continuations=0;
  for (const {entry,end,lengths} of ranges) {
    check(lengths.length===1,"Expected separate leaf calls");
    let i=entry;
    while (i<end && sizes.has(part.pcs[i])) i+=sizes.get(part.pcs[i]);
    check(i<=end && i>entry,"Invalid leaf path boundary");
    retired+=i-entry;
    prefixes?.push(i-entry);
    if (i<end) {
      exits.add(part.pcs[i]);
      continuations++;
    }
  }
  return {retired,continuations,exits:[...exits].map(pc=>pc.toString(16)),
    blocks:path.blocks.map(({pc,steps})=>[pc.toString(16),steps])};
}
