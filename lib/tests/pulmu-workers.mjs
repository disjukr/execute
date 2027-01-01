// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import { readFileSync } from "node:fs";
import { runInNewContext } from "node:vm";
import { createPulmuPacks } from "../../pulmu/tier3/pack/packs.mjs";
import { encodePulmuPack } from "../../pulmu/tier3/pack/encode.mjs";
import { pulmuSourceKey, trainPulmu, pulmuLayouts, pulmuTraining } from "../../pulmu/tier3/profile/training.mjs";
import { createPulmuCompiler, pulmuGuestLoad } from "../../pulmu/runtime/js/scheduler.mjs";
import { resolvePulmuInput } from "../../pulmu/runtime/js/optimize.mjs";
import { pulmuCyclePasses, pulmuFunctionBits, pulmuPassRequest } from "../../pulmu/tier2/specialize/function-options.mjs";
import { createPulmuBaselineBroker, createPulmuBaselineClient, createPulmuNotifications } from "../../pulmu/tier1/baseline/broker.mjs";
import { createPulmuPageClient, createPulmuPageRegistry } from "../../pulmu/runtime/js/pages.mjs";
import { createPulmuHistory } from "../../pulmu/runtime/profile/history.mjs";
import { pulmuImageKey } from "../browser/pe.js";
import { collectPulmu } from "./pulmu-trace.ts";
import { BaselineDemand } from "../../pulmu/tier1/baseline/demand.mjs";
import { PassDemand } from "../../pulmu/tier2/promotion/budget.mjs";
import { passSite, priorPass, passReceipt, recordPass } from "../../pulmu/tier2/promotion/feedback.mjs";
import { expandTransfers, extendBoundaries, internalCall, observedCaller, observedIndirectCaller, sharedCallPrefix, sharedCallIndex, orderTransfers, TransferDemand } from "../../pulmu/tier2/trace/demand.mjs";
import {PathCandidates, pathSource, pricePath, replacePath, rotationCost} from "../../pulmu/tier2/promotion/candidates.mjs";

test("a guarded indirect nomination requires an unambiguous continuation from the actual peer",()=>{
  for(const root of [0x401000n,0x140001000n]) {
    const target=root-4096n,site=root+7n;
    const first={pc:root,size:2,writes:true,visits:7000};
    const tail={pc:site,size:3,visits:4100};
    const calls=[{pc:site,count:4500},{pc:site,count:700},{pc:site+11n,count:10000}];
    const nominate=(changes,ret=calls)=>observedIndirectCaller(root,target,[tail,{...first,...changes}],ret);
    assert.deepEqual(nominate(),{...first,site,visits:5200,matched:5200,indirect:true});
    for(const change of [{visits:4095},{writes:false},{size:8},{branch:7100},{ret:true}])
      assert.equal(nominate(change),undefined);
    assert.equal(nominate({},[]),undefined);
    assert.equal(nominate({},[{pc:site,count:4095}]),undefined);
    assert.equal(nominate({},[...calls,{pc:site-1n,count:10000}]),undefined);
    assert.equal(observedIndirectCaller(root,root+100n,[first,tail],calls),undefined);
  }
});

test("guarded indirect nomination with shared returns requires one live local continuation",()=>{
  for(const root of [0x4010a0n,0x1400010a0n]) {
    const target=root-4096n;
    const first={pc:root,size:2,writes:true,visits:12000};
    const run=(hex,extra={},returns=[])=>{
      const code=Buffer.alloc(4096,0xcc);
      const n=code.write("b82a000000"+hex,Number(root&4095n),"hex");
      const pc=root+BigInt(n);
      return observedIndirectCaller(root,target,[first,{pc,visits:6300,...extra}],returns,code);
    };
    for(const code of ["ffd7","41ffd7","ff13","ff143b","ff542408","ff15b2030000","ff941abe000000","ff1425f1200000"]) {
      const offer=run(code);
      assert.equal(offer.site,root+5n+BigInt(code.length/2));
      assert.equal(offer.visits,6300);
      assert.equal(offer.indirect,true);
      assert.equal(offer.matched,0);
      assert.equal(offer.sharedReturn,true);
      assert.equal(run(code,{visits:4095}),undefined);
    }
    for(const code of ["ffe0","ff1b","ff148b00","ff14","ff15abcd","ff15aaaaffd1","ff15abcd123400"])
      assert.equal(run(code),undefined);
    assert.equal(run("ffd7",{},[{pc:root+6n,count:4200}]).site,root+6n);
    assert.equal(run("ffd7",{},[{pc:root+7n,count:90}]),undefined);
  }
});

test("a dispatch prefix keeps the actual interior call separate from the entry and return",()=>{
  for(const wide of [false,true]){
    const base=wide?0x401234000n:0x1234000n,peer=base+4096n;
    const bytes=Buffer.alloc(4096,0x90);
    const row=(at,size,visits=10000)=>({pc:base+BigInt(at),size,visits,branch:0});
    const put=at=>{bytes[at]=0xe8;bytes.writeInt32LE(4096-at-5,at+1);};
    put(9);put(26);
    const rows=[row(0,1),row(4,2),row(14,3),row(25,2,8000),row(31,2),row(60,3,4)];
    const candidate=observedCaller(bytes,base,peer,rows,wide);
    assert.equal(candidate.pc,base);
    assert.deepEqual(candidate.prefix,[base+4n,base+31n,base+25n]);
    assert.equal(candidate.site,base+14n);
    // The first E8 is within 15 bytes of the entry but belongs to
    // another block. An actual direct entry needs no extra labels.
    assert.equal(observedCaller(bytes,base+4n,peer,rows,wide).prefix,undefined);
    assert.equal(observedCaller(bytes,base+14n,peer,rows,wide).site,base+31n);
    assert.equal(observedCaller(bytes,base+60n,peer,rows,wide),undefined);
    assert.equal(observedCaller(bytes,base,peer+1n,rows,wide),undefined);
    rows[0].ret=true;
    assert.equal(observedCaller(bytes,base,peer,rows,wide).site,base+14n);
    rows[1].branch=18000;
    rows[3].visits=7;
    assert.equal(observedCaller(bytes,base,peer,rows,wide),undefined);
  }
});

test("shared dispatch roots reserve only existing labels at one decoded call",()=>{
  const site=0x10c0n,via=0x10b0n;
  const first={pc:0x1000n,site,prefix:[via,0x1010n,0x1020n,0x1030n,0x1040n]};
  const second={pc:0x1040n,site,prefix:[via,first.pc]};
  const direct={pc:via,site};
  const other={pc:0x1030n,site,prefix:[via+1n]};
  const cold={...second,pc:0x1050n};
  assert.equal(sharedCallPrefix([direct],()=>true),undefined);
  assert.equal(sharedCallPrefix([first],()=>false),undefined);
  const plan=sharedCallPrefix([direct,first,cold,other,second],pc=>pc===0x1020n);
  assert.deepEqual(plan,{site,via,roots:[first.pc,via,second.pc,0x1020n],rest:[0x1010n,0x1030n]});
  assert.equal(sharedCallIndex(plan,first),0);
  assert.equal(sharedCallIndex(plan,direct),1);
  assert.equal(sharedCallIndex(plan,second),2);
  assert.equal(sharedCallIndex(plan,other),-1);
  assert.equal(sharedCallIndex(plan,cold),-1);
  assert.equal(sharedCallIndex(plan,{...second,site:site+1n}),-1);
  assert.equal(sharedCallIndex(plan,{...second,prefix:other.prefix}),-1);
  assert.deepEqual(first.prefix,[via,0x1010n,0x1020n,0x1030n,0x1040n]);
});

test("an internal call requires a live public callee and a measured return in the same region",()=>{
  const owner={edges:[],observer:{},blocks:[0x1100n,0x21n,0x1130n,0x1210n,0x25n,0x1270n]};
  const rows=new Map(owner.blocks.map(pc=>[pc,{pc,owner,visits:100000}]));
  const resolve=site=>site===0x21n?0x1100n:site===0x25n?0x1210n:undefined;
  const pick=(lookup=()=>owner)=>internalCall(rows,owner,resolve,lookup);
  assert.equal(pick(),undefined);
  const first=rows.get(0x1130n),other=rows.get(0x1270n);
  first.target=0x21n;
  first.visits=4095;
  assert.equal(pick(),undefined);
  first.visits=12000;
  assert.deepEqual(pick(pc=>pc===0x1100n?owner:undefined),{head:0x1100n,site:0x21n,votes:12000});
  assert.equal(pick(()=>({})),undefined);
  other.target=0x25n;
  rows.get(0x25n).visits=8000;
  assert.equal(pick().head,0x1100n);
  rows.get(0x25n).visits=15000;
  assert.equal(pick().head,0x1210n);
  const retry=site=>internalCall(rows,owner,resolve,()=>owner,site);
  assert.deepEqual(retry(0x21n),{head:0x1100n,site:0x21n,votes:12000});
  assert.equal(retry(0x20n),undefined);
  other.owner={};
  first.owner={};
  assert.equal(pick(),undefined);
  first.owner=owner;
  owner.joining=true;
  assert.equal(pick(),undefined);
  owner.joining=false;
  owner.rejectedPeer=0n;
  assert.equal(pick(),undefined);
});

test("a pending interior call refreshes the head owner without publishing a private continuation",()=>{
  const head=0x1200n,site=16n,extra=0x2020n;
  const owner=()=>({tier:1,run(){},observer:{},blocks:[head,site],edges:[]});
  const one=owner(),two=owner(),pool=new PathCandidates();
  const holder=pool.start(head,extra,one,two,2,8000);
  assert(holder);
  assert.equal(pool.start(head,site,one,one,2,8000,null,[head,site]),undefined);
  pool.finish(holder);
  const fresh=owner(),requests=[];
  const drain=()=>pool.refresh(pc=>pc===head?fresh:undefined,(...args)=>{
    requests.push(args);
    assert.equal(args[2],fresh);
    assert.equal(args[3],fresh);
  });
  drain();
  assert.equal(requests.length,1);
  const trial=pool.start(head,site,fresh,fresh,2,8000,null,[head,site]);
  pool.finish(trial,[extra],true);
  drain();
  assert.equal(requests.length,2);
  assert.deepEqual([...pool.required(head,site)],[extra]);
  fresh.blocks=[head];
  pool.observed(head);
  drain();
  assert.equal(requests.length,2);
  pool.forget(0n);
  fresh.blocks.push(site);
  pool.observed(head);
  drain();
  assert.equal(requests.length,2);
});

test("path candidates refresh only changed peers and cap growth across live jobs",()=>{
  const owner=()=>({run(){}, observer:{},blocks:[0n]});
  const one=owner(),two=owner(),pool=new PathCandidates();
  const first=pool.start(0n,4096n,one,two,2,10000);
  assert(first);
  assert.equal(pool.start(4096n,0n,two,one,2,10000),undefined);
  const next=pool.start(4096n,0n,two,one,3,10000);
  assert(next);
  assert.equal(pool.start(0n,4096n,one,two,4,10000),undefined);
  pool.finish(first);
  assert.equal(pool.changed,true);
  const waiting=[];
  pool.refresh(pc=>pc===0n?one:two,(a,b)=>waiting.push([a,b]));
  assert.deepEqual(waiting,[[0n,4096n]]);
  pool.finish(next);
  pool.joined([8192n]);
  assert.equal(pool.changed,false);
  pool.joined([0n,4096n,0n]);
  const seen=[];
  const drain=()=>pool.refresh(pc=>pc===0n?one:two,(a,b)=>seen.push([a,b]));
  drain();
  drain();
  assert.deepEqual(seen,[[0n,4096n]]);
  for(let n=4;n<=9;n++) {
    const job=pool.start(0n,4096n,one,two,n,10000);
    assert(job);
    pool.finish(job);
  }
  assert.equal(pool.start(0n,4096n,one,two,10,10000),undefined);
  pool.forget(4096n);
  const reset=pool.start(0n,4096n,one,two,2,10000);
  assert(reset);
  pool.observed(0n);
  pool.forget(4096n);
  pool.finish(reset);
  drain();
  assert.equal(seen.length,1);
  const pending=[];
  for(let i=0n;i<16n;i++) {
    const job=pool.start(8192n*i,8192n*i+4096n,owner(),owner(),2,10000);
    assert(job);
    pending.push(job);
  }
  assert.equal(pool.start(32n*4096n,33n*4096n,owner(),owner(),2,10000),undefined);
  for(const job of pending)pool.finish(job);
  assert.equal(pool.changed,true);
  for(let i=16n;i<65n;i++)pool.finish(pool.start(8192n*i,8192n*i+4096n,owner(),owner(),2,10000));
  pool.observed(0n);
  assert.equal(pool.changed,false);
});

test("blocked nominations survive either worker order, but not coverage or invalidation",()=>{
  const owner=()=>({run(){},observer:{},blocks:[0n,1n]});
  for (const reverse of [false,true]) for (const after of ["compete","covered","partial","forget","borrowed"]) {
    const pool=new PathCandidates();
    const one=owner(),two=owner();
    const jobs=[pool.start(0n,4096n,one,two,2,10000),pool.start(4096n,0n,two,one,3,30000)];
    assert(jobs.every(Boolean));
    if(reverse)jobs.reverse();
    assert.equal(pool.start(1n,4097n,one,two,3,40000,null,[1n,4097n,8192n]),undefined);
    assert.equal(pool.changed,false);
    pool.finish(jobs[0]);
    if(after==="covered" || after==="partial")
      pool.covered(new Map([[4097n,1n]]),new Set(after==="covered"?[1n,4097n,8192n]:[1n,4097n]));
    if(after==="forget")pool.forget(4096n);
    if(after==="borrowed")pool.forget(8192n);
    const current=owner(),started=[];
    const drain=()=>pool.refresh(pc=>pc<4096n?one:current,(a,b,x,y)=>{
      const job=pool.start(a,b,x,y,6,50000);
      if(job)started.push(job);
    });
    drain();
    assert.equal(started.length,0);
    pool.finish(jobs[1]);
    drain();
    drain();
    assert.equal(started.length,after==="compete" || after==="partial"?1:0);
    if(started.length) {
      assert.equal(started[0].two,current);
      pool.finish(started[0]);
    }
    assert.equal(pool.changed,false);
  }
});

test("rotated path nominations wait for actual coverage and retry disjoint owners on a miss",()=>{
  for(const after of ["reject","partial","other","complete","invalidate"]) {
    const pool=new PathCandidates();
    const pcs=[0n,4096n,8192n,12288n,16384n];
    const owner=pc=>({run(){},blocks:[pc],observer:{}});
    const [a,b,c,d]=pcs.map(owner);
    const job=pool.start(pcs[0],pcs[1],a,b,5,10000,null,pcs);
    const other=pcs.slice(2).concat(pcs.slice(0,2));
    assert.equal(pool.start(pcs[2],pcs[3],c,d,5,10000,null,other),undefined);
    // A label that did not belong to either pair is still a dependency.
    if(after==="invalidate") pool.forget(pcs[4]);
    pool.finish(job);
    if(after==="partial" || after==="other" || after==="complete") {
      const ends=new Map([after==="other"?pcs.slice(0,2):pcs.slice(2,4)]);
      pool.covered(ends,new Set(after==="partial"?pcs.slice(0,4):pcs));
    }
    const again=[],current=owner(pcs[2]);
    pool.refresh(pc=>pc===pcs[2]?current:d,(x,y,one,two)=>{
      again.push(pool.start(x,y,one,two,5,11000,null,other));
    });
    if(after==="complete" || after==="invalidate") assert.deepEqual(again,[]);
    else {
      assert.equal(again.length,1);
      assert.equal(again[0].one,current);
      assert.equal(again[0].attempt,1);
      pool.finish(again[0]);
    }
  }
});

test("only a bounded chain back to this handoff borrows beyond the speculative budget",()=>{
  for(const [size,back] of [[5,0],[8,0],[9,0],[6,1],[7,4],[5,-1]]) {
    const labels=Array.from({length:size},(_,i)=>BigInt(4096*i));
    const links=new Map(labels.map((pc,i)=>[pc,labels[i+1]??labels[back]]));
    const row=pc=>({pc,visits:8000,peer:links.get(pc)});
    const first=row(0n),second=row(4096n);
    const rows=new Map([[0n,first],[4096n,second]]);
    let lookups=0;
    expandTransfers(rows,first,second,pc=>{
      assert(!rows.has(pc));
      rows.set(pc,row(pc));
      return true;
    },undefined,pc=>{ ++lookups; return links.get(pc); });
    assert(lookups<=6);
    assert.deepEqual([...rows.keys()],back===0 && size<=8?labels:labels.slice(0,4));
  }
});

test("a new baseline can retry only its last stale nomination within the original cap",()=>{
  const pool=new PathCandidates(),owner=()=>({run(){},observer:{},blocks:[0n,1n]});
  const one=owner(),two=owner();
  pool.watch(0n,4096n);
  pool.watch(4096n,0n);
  assert(pool.watches([4096n]));
  assert(!pool.watches([8192n]));
  const jobs=[];
  const drain=()=>pool.refresh(pc=>pc===0n?one:two,(a,b,x,y)=>{
    const job=pool.start(a,b,x,y,3,40000,null,[0n,4096n,2n]);
    if(job)jobs.push(job);
  });
  pool.joined([0n]);
  drain();
  assert.equal(jobs.length,1);
  const grown=pool.start(0n,4096n,one,two,4,40000,null,[0n,4096n,1n,2n]);
  pool.finish(jobs[0]);
  pool.stale(jobs[0]);
  assert(!pool.changed);
  pool.finish(grown);
  pool.stale(grown);
  drain();
  assert.equal(jobs.length,2);
  for(let i=0;i<8;i++) {
    const job=jobs.at(-1);
    pool.finish(job);
    pool.stale(job);
    drain();
  }
  assert.equal(jobs.length,7);
  pool.forget(4096n);
  assert(!pool.watches([0n]));
  const job=pool.start(0n,4096n,one,two,2,50000,null,[0n,4096n]);
  pool.finish(job);
  pool.forget(0n);
  pool.stale(job);
  assert(!pool.changed);
});

test("an interior transfer wakes only paths that can grow through it",()=>{
  const owner=()=>({run(){},observer:{},blocks:[0n,2n]});
  const one=owner(),two=owner(),pool=new PathCandidates();
  const nominate=roots=>pool.start(0n,4096n,one,two,roots.length,32000,null,roots);
  const a=[0n,4096n,2n,8192n];
  pool.finish(nominate(a));
  pool.finish(pool.start(2n,4096n,one,two,2,12000,null,[2n,4096n]));
  const rows=[];
  const read=()=>pool.refresh(pc=>pc===4096n?two:one,(a,b)=>rows.push([a,b]));
  pool.observed(8192n);
  read();
  assert.deepEqual(rows,[[0n,4096n]]);
  assert.equal(nominate(a.toReversed()),undefined);
  // A new live continuation at equal cardinality still changes the CFG.
  const later=nominate([0n,4096n,2n,12288n]);
  assert(later);
  pool.finish(later);
  pool.joined([8192n]);
  assert.equal(pool.changed,false);
  pool.joined([12288n]);
  assert.equal(pool.changed,true);
  pool.forget(12288n);
  read();
  pool.observed(4096n);
  read();
  assert.deepEqual(rows,[[0n,4096n],[2n,4096n]]);
});

test("a denied label can complete a smaller path without consuming unrelated attempts",()=>{
  const pool=new PathCandidates(), a=0n,b=4096n, next=0x8000n;
  const left={run(){},observer:{},blocks:[a]},right={run(){},observer:{},blocks:[b]};
  function submit(...extra) {
    const labels=[a,b,...extra];
    return pool.start(a,b,left,right,labels.length,13000,null,labels);
  }
  const first=submit(2n,4n);
  const second=submit(2n,4n,6n);
  pool.finish(second,[next],true);
  pool.finish(first,[2n*next]);
  assert.deepEqual([...pool.required(b,a)],[next]);
  const changes=[];
  const refresh=()=>pool.refresh(pc=>pc===a?left:right,(...args)=>changes.push(args));
  refresh();
  assert.equal(changes.length,1);
  assert(!submit(6n,7n,8n,9n));
  pool.observed(next);
  refresh();
  assert.equal(changes.length,2);
  const last=submit(next);
  assert(last);
  pool.forget(next);
  pool.finish(last,[0x100n]);
  refresh();
  assert.equal(changes.length,2);
  assert.equal(pool.required(a,b),undefined);
  assert(submit());
});

test("a requested owner supplies its colder return arm within the boundary budget",()=>{
  const roots=[0n,1n],owner={},other={};
  const first={pc:0n,owner:other},arm={pc:10n,owner},callee={pc:9n,owner};
  const hot={pc:20n,owner:other},cold={pc:21n,owner:other};
  const evidence=new Map([first,arm,callee,hot,cold].map(row=>[row.pc,row]));
  const required=new Set([9n,30n]);
  const full=extendBoundaries(roots,[first,hot,callee],evidence,required);
  assert.deepEqual(full.roots,[0n,1n,9n,20n,10n]);
  assert.deepEqual(full.rows,[callee,first,hot,arm]);
  assert.equal(full.pairCount,2);
  const many=Array.from({length:127},(_,i)=>BigInt(i+128));
  const limit=extendBoundaries(many,[hot],evidence,required);
  assert.deepEqual(limit.roots,[...many,9n]);
  assert.deepEqual(limit.rows,[callee]);
  assert.deepEqual(extendBoundaries(roots,[first],evidence,new Set([30n])).roots,roots);
});

test("mandatory callees cannot cycle through alternating partial requests",()=>{
  const pool=new PathCandidates(), a=1n,b=2n;
  const left={run(){},observer:{},blocks:[a]},right={run(){},observer:{},blocks:[b]};
  function submit(...extra) {
    const labels=[a,b,...extra];
    return pool.start(a,b,left,right,labels.length,45000,null,labels);
  }
  pool.finish(submit(),[3n],true);
  pool.finish(submit(3n),[4n],true);
  pool.finish(submit(3n,4n),[5n],true);
  assert.deepEqual([...pool.required(a,b)],[3n,4n,5n]);
  assert(!submit(3n,5n));
  assert(!submit(4n,5n,6n));
  const complete=submit(3n,4n,5n);
  assert.equal(complete.attempt,4);
  pool.finish(complete);
});

test("an advisory missing label allows a different arm to become hot",()=>{
  const pool=new PathCandidates(), a=0n, b=4096n;
  const left={run(){},observer:{},blocks:[a]},right={run(){},observer:{},blocks:[b]};
  const first=pool.start(a,b,left,right,2,13000,null,[a,b]);
  pool.finish(first,[8192n]);
  assert(!pool.start(a,b,left,right,2,14000,null,[a,b]));
  const next=pool.start(a,b,left,right,3,15000,null,[a,b,8n]);
  assert(next);
  pool.finish(next);
  assert(!pool.required(a,b)?.size);
});

test("Tier 1 fill requests use separate page coverage and region keys",()=>{
  const jobs=[], replies=[];
  const broker=createPulmuBaselineBroker((request,finish)=>{
    jobs.push(request);
    finish({module:{fill:request.byteFills},starts:request.entries,wasmBytes:10});
  },(_,reply)=>replies.push(reply));
  const input={bytes:new Uint8Array(4096),longMode:false,shared:2,maximum:2n,
    advice:"returns",entries:[0],hints:[0],installed:[]};
  for (const byteFills of [false,true,true,false]) {
    broker.handle({},{...input,id:replies.length,byteFills});
    assert.equal(replies.at(-1).module.fill,byteFills);
  }
  assert.equal(jobs.length,2);
  assert.notEqual(jobs[0].coverage,jobs[1].coverage);
  for (const [byteFills,countPasses] of [[true,false],[false,false],[false,true]])
    broker.handle({},{...input,id:replies.length,byteFills,countPasses,tier:"tier1",
      windows:[{delta:0n,length:4096}],entries:[0n],edges:[]});
  assert.equal(new Set(jobs.slice(2).map(job=>job.key)).size,3);
});

test("the compiler broker delivers the unresolved branch without a module",()=>{
  const replies=[];
  const broker=createPulmuBaselineBroker((_,finish)=>finish({missing:[-15n],waitingForLabels:true,elapsed:0.2,
    unsupported:true,refusal:"spineNoLabel"}),
    (_,value)=>replies.push(value));
  const input={bytes:new Uint8Array(4096),tier:"tier2",longMode:true,shared:2,maximum:2n,entries:[0n,8n],
    windows:[{delta:0n,length:4096}],edges:[],hotPath:true,advice:new Uint32Array([8192,4097]),
    weights:BigUint64Array.of(1000n,1000n)};
  broker.handle({},{id:1,...input});
  assert.equal(replies[0].module,undefined);
  assert.deepEqual(replies[0].missing,[-15n]);
  assert.equal(replies[0].waitingForLabels,true);
  assert.equal(replies[0].refusal,undefined);
  broker.handle({},{id:2,...input,countPasses:true});
  assert.equal(replies[1].unsupported,true);
  assert.equal(replies[1].refusal,"spineNoLabel");
});

test("a private graph can reconsider one still-dispatched interior cycle after publication",()=>{
  const incoming=0x1000n,inner=0x1010n,peer=0x2000n,labels=[incoming,peer,inner];
  for(const change of ["stable","wrong dispatch","new head","new source","new peer","pending","invalidated","waiting"]) {
    const left={tier:1,observer:{}},right={tier:1,observer:{}};
    const shape={head:incoming,closed:true,spine:0,labels:new Set(labels)};
    const proposal={shape,source:left,a:incoming,b:peer};
    const map=new Map([[incoming,{proposal}],[inner,left],[peer,right]]);
    const lookup=pc=>map.get(pc),pool=new PathCandidates();
    const first=pool.start(inner,peer,left,right,labels.length,4096,null,labels);
    assert(first);
    if(change!=="pending")pool.finish(first,change==="waiting"?[0x3000n]:undefined,true);
    let armed=false;
    const live=(pc,to,arm)=>{
      assert.equal(pc,inner);
      assert.equal(to,peer);
      if(arm) armed=true;
      return arm || change!=="wrong dispatch";
    };
    assert(!pool.checkCoverage({...proposal,shape:{...shape,closed:false}},lookup,live));
    if(change==="waiting") {
      assert(!pool.checkCoverage(proposal,lookup,live));
      assert(!armed);
      assert(pool.required(inner,peer).has(0x3000n));
      continue;
    }
    assert(pool.checkCoverage(proposal,lookup,live));
    assert(armed);
    assert(!pool.checkCoverage(proposal,lookup,live));
    assert(!pool.reviewCoverage(peer,inner,lookup,live));
    assert(!pool.start(inner,peer,left,right,labels.length,50000,null,labels));
    if(change==="new head")map.set(incoming,{proposal:{shape,source:left}});
    if(change==="new source")map.set(inner,{tier:1,observer:{}});
    if(change==="new peer")map.set(peer,{tier:1,observer:{}});
    if(change==="invalidated")pool.forget(inner&-4096n);
    assert.equal(!!pool.reviewCoverage(inner,peer,lookup,live),change==="stable");
    assert(!pool.reviewCoverage(inner,peer,lookup,live));
    if(change==="stable") {
      const repeated=pool.start(inner,peer,left,right,labels.length,50000,null,labels);
      assert.equal(repeated.attempt,2);
      pool.finish(repeated);
      assert(!pool.start(inner,peer,left,right,labels.length,50000,null,labels));
    }
  }
});

test("a priced loop pays for bypassing another loop's head without displacing it",()=>{
  const loop=(head,steps)=>({head,closed:true,labels:new Set(steps.map(([pc])=>pc)),
    blocks:steps.map(([pc,steps])=>({pc,steps}))});
  const old={shape:loop(1n,[[1n,1],[2n,1],[3n,8]]),a:1n,b:3n,
    ends:new Map([[1n,3n]]),gain:100};
  const offer={shape:loop(2n,[[2n,1],[1n,1],[4n,8]]),a:2n,b:4n,priced:true,
    ends:new Map([[2n,4n]]),active:new Set([old]),gain:90};
  const admit=changes=>replacePath({...offer,...changes},100000,1.1,1000);
  // Two of three labels remain but only two of ten instructions.
  assert.equal(admit({}),undefined);
  assert.deepEqual(admit({gain:92}),[]);
  assert.deepEqual(admit({shape:loop(2n,[[2n,1],[1n,1],[3n,8]])}),[]);
  assert.deepEqual(admit({shape:loop(4n,[[4n,8],[1n,1]])}),[]);
  assert.deepEqual(admit({shape:loop(2n,[[2n,1],[4n,8]])}),[]);
  assert.deepEqual(admit({shape:{...offer.shape,closed:false}}),[]);
  assert.deepEqual(admit({priced:false}),[]);
  // Two overlapping loops on the same route debit only the larger loss.
  const peer={...old,shape:loop(4n,[[4n,1],[2n,1],[3n,8]]),gain:96};
  assert.deepEqual(admit({active:new Set([old,peer]),gain:92}),[]);
  assert.equal(admit({active:new Set([peer,old])}),undefined);
});

test("rotated loops credit only the new part of an applied pass",()=>{
  const loop=(head,pairs)=>({head,closed:true,labels:new Set(pairs.map(([pc])=>pc)),
    blocks:pairs.map(([pc,steps])=>({pc,steps}))});
  const selection={applied:"feasible"};
  const old={shape:loop(1n,[[1n,1],[2n,1],[3n,8]]),a:1n,b:3n,
    ends:new Map([[1n,3n]]),gain:100,extra:80,selection};
  const quote={shape:loop(2n,[[2n,1],[1n,1],[4n,8]]),a:2n,b:4n,priced:true,
    ends:new Map([[2n,4n]]),active:new Set([old]),gain:92,extra:30,selection};
  const admit=changes=>replacePath({...quote,...changes},100000,1.1,1000);
  // Losing eight steps costs 80 ns. The retained pair was worth
  // 16 ns in the old pass and 6 ns in the new one. Charge 6 once.
  assert.deepEqual(rotationCost(old,quote),{total:10,omitted:8,bypassNs:80,common:2,overlapNs:6});
  assert.equal(admit({}),undefined);
  assert.deepEqual(admit({gain:98}),[]);
  assert.deepEqual(admit({extra:0}),[]);
  assert.deepEqual(admit({selection:undefined}),[]);
  assert.deepEqual(admit({shape:{...quote.shape,closed:false}}),[]);
  assert.deepEqual(admit({shape:loop(2n,[[2n,1],[1n,1],[3n,8]])}),[]);
  assert.deepEqual(admit({selection:{applied:"continuation"}}),[]);
  assert.deepEqual(admit({active:new Set([{...old,extra:undefined}])}),[]);
  assert.deepEqual(admit({priced:false}),[]);
  const short={...quote,shape:loop(2n,[[2n,2],[1n,1],[4n,1]])};
  assert.deepEqual(rotationCost(old,short),{total:10,omitted:8,bypassNs:80,common:2,overlapNs:15});
  // Overlapping owners still charge the single largest loss.
  const peer={...old,shape:loop(4n,[[4n,1],[2n,1],[3n,8]]),gain:90,extra:20};
  assert.deepEqual(admit({active:new Set([old,peer]),gain:98}),[]);
  assert.equal(admit({active:new Set([peer,old])}),undefined);
});

test("path candidates pay for extra crossings and measured side exits only once",()=>{
  const first=0n,second=4096n,third=8192n;
  const owners=new Map([first,second,third].map(pc=>[pc,{run(){},observer:{inputs:4,outputs:4}}]));
  const lookup=pc=>owners.get(pc);
  const layout={frameInputs:8,frameOutputs:8};
  const route=(head,links,closed=true)=>({head,closed,spine:links.length,
    blocks:links.map(([pc,next,arm=0])=>({pc,next,arm,checks:0}))});
  const early=route(first,[[first,second],[second,first]]);
  const late=route(second,[[second,first,1],[first,second],[third]]);
  const quote=shape=>pricePath(shape,lookup,layout,first,second,1,new Map([[second,0.5]]));
  const prefix={...quote(early),bytes:1024,source:lookup(first)};
  owners.set(first,{proposal:prefix});
  assert.equal(pathSource(lookup(first)),prefix.source);
  assert.equal(replacePath(quote(early),200000,0.001,1024),undefined);
  const offer=quote(late);
  assert.equal(offer.gain-prefix.gain,11.5);
  assert.equal(replacePath(offer,100,1,2048),undefined);
  assert.equal(replacePath(offer,200000,3,2048),undefined);
  assert.equal(replacePath(offer,200000,1,2000000),undefined);
  assert.deepEqual(replacePath(offer,200000,1,2048),[prefix]);
  prefix.replaced=true;
  assert.equal(replacePath(offer,200000,0,2048),undefined);
});

test("launches with the same guest PID and TID retain separate cumulative DLL counters", () => {
  const target = {}, trace = collectPulmu(target);
  function report(group, count) {
    trace({kind:"pulmuStats", group, pid:32, tid:36, final:false, retired:count,
      charged:2n*count, calls:count, builtinCalls:count, precompiledRetired:count, misses:0n});
  }
  report(1,20n);
  report(2,3n);
  report(1,25n);
  const summary = target.pulmuStats();
  assert.equal(summary.threads,2);
  assert.equal(summary.charged,"56");
  assert.equal(summary.builtinCalls,"28");
  assert.equal(summary.precompiledRetired,"28");
});

test("trace snapshots report real page counters and sampled work per installation", () => {
  const target={}, trace=collectPulmu(target);
  const sample={instance:6, pc:0x140005010n, tier:"tier1", pageKey:"page-at-install", rva:0x5010, calls:12n, retired:35n,
    misses:3n, shortBudget:2n, longest:17n, timing:{samples:2,ns:1750000,retired:31}};
  const stats={kind:"pulmuStats",group:1,pid:4,tid:5,final:false,retired:35n,charged:60n,
    tier2Retired:0n,precompiledRetired:0n,calls:12n,builtinCalls:0n,misses:3n,shortBudget:2n,repairs:1n,
    cpuMs:4,serviceMs:5,installMs:0.25};
  trace({...stats,entries:[sample]});
  trace({...stats,repairs:3n,shortBudget:5n});
  const snapshot=target.pulmuSnapshot();
  assert.equal(snapshot.stats.shortBudget,"2");
  assert.equal(snapshot.stats.repairs,"1");
  assert.equal(target.pulmuStats().repairs,"3");
  assert.equal(snapshot.entries[0].elapsed,1.75);
  assert.equal(snapshot.entries[0].instance,6);
  assert.equal(snapshot.entries[0].pageKey,"page-at-install");
  assert.equal(snapshot.entries[0].shortBudget,"2");
  assert(!("functionCommits" in snapshot.entries[0]));
  for (const functionCommits of [0,29]) {
    const functionPaths={started:functionCommits+3,ready:functionCommits+2,arms:[[7,functionCommits],[7,0]]};
    trace({...stats,entries:[{...sample,tier:"tier2",functionCommits,functionPaths}]});
    const captured=target.pulmuSnapshot().entries[0];
    assert.equal(captured.functionCommits,functionCommits);
    assert.deepEqual(captured.functionPaths,functionPaths);
  }
  assert.deepEqual(snapshot.stats.execution,{cpuMs:4,serviceMs:5,installMs:0.25});
});

test("baseline timings sum the latest report from each CPU without mutating snapshots", () => {
  const target={}, trace=collectPulmu(target);
  function report(tid,worker,deliveryMs) {
    trace({kind:"pulmuStats", group:1, pid:32, tid, final:false, retired:0n,
      charged:0n, calls:0n, builtinCalls:0n, precompiledRetired:0n, misses:0n,
      baseline:{worker,deliveryMs,installed:worker-1,module:0,received:worker,failed:0,
        cancelled:0,superseded:1,compileMs:deliveryMs/2,linkDelayMs:1}});
  }
  report(36,1,5);
  report(40,5,12);
  const previous=target.pulmuSnapshot();
  report(36,2,10);
  const {baseline}=target.pulmuStats();
  assert.equal(previous.stats.baseline.worker,6);
  assert.equal(baseline.worker,7);
  assert.equal(baseline.installed,5);
  assert.equal(baseline.deliveryMs,22);
  assert.equal(baseline.compileMs,11);
  assert.equal(baseline.linkDelayMs,2);
  assert.deepEqual(target.pulmuSnapshot().stats.baseline,baseline);
  assert.deepEqual(target.pulmuThreads().map(t=>t.baseline.worker),[2,5]);
});

const image = {
  base:0x140000000n, size:0x6000, entry:0x1000, unwind:0x4000, unwindSize:36, key:"test", main:true,
};
// (module (func (export "f")))
const moduleBytes = Buffer.from("0061736d0100000001040160000003020100070501016600000a040102000b","hex");
const module = new WebAssembly.Module(moduleBytes);

const dllBytes = new Uint8Array([1,2,3]);

function testPack() {
  const body = {wasm:moduleBytes};
  const entries = [0x1000,0x10f0,0x2010].map(rva => ({
    fn:{rva,span:3,preferred:rva === 0x10f0},source:dllBytes,body,foldedLoops:1,unrolledLoops:2,
  }));
  const {data,digest,size,ranges:[range]} = encodePulmuPack([{key:image.key,entries}]);
  const {start,end,first,count} = range;
  const manifest = {files:[{name:"test.bin",digest,size}],images:{test:[[start,end,0,first,count]]}};
  return {manifest,data};
}

test("offline layout training counts disagreement and matches the precise built-in DLL source", async () => {
  const {manifest,data} = testPack();
  const report = {manifest,images:[{key:"test",name:"math.dll"}]};
  const row = (length,calls,balance=calls) => ({cache:"pack",rva:0x10f0,calls,
    training:{key:"test",length,balance},image:"private.exe",pc:"9999"});
  const train = (...rows) => trainPulmu(report, () => new Response(data), rows);
  const id = pulmuSourceKey("math.dll",0x10f0,dllBytes);
  const result = await train(row(2,20,18),row(2,3),row(3,9),row(0,1),row(2,1,3),
    {...row(1,100),linked:true},{...row(1,100),cache:"disk"});
  assert.deepEqual(result,{version:1,layouts:{[id]:{length:2,calls:33,votes:21}},preferred:[id]});
  assert.ok(pulmuTraining(result).preferred.has(id));
  assert.deepEqual(await train({...row(1,13),linked:true}),{version:1,layouts:{},preferred:[id]});
  assert.deepEqual(await train(row(1,0)),{version:1,layouts:{}});
  for (const preferred of [42,[1],["abc"],id])
    assert.throws(() => pulmuTraining({...result,preferred}),/Invalid/);
  const hints = pulmuLayouts(result);
  assert.equal(hints.get(id),2);
  assert.equal(hints.get(pulmuSourceKey("other.dll",0x10f0,dllBytes)),undefined);
  assert.equal(hints.get(pulmuSourceKey("math.dll",0x2010,dllBytes)),undefined);
  assert.equal(hints.get(pulmuSourceKey("math.dll",0x10f0,Buffer.from([1,2,4]))),undefined);
  for (const rows of [[row(2,6),row(1,6)],[row(1,1)],[row(2,8,3)],[row(4,9)],[row(0,21)]])
    assert.deepEqual((await train(...rows)).layouts,{});
  assert.throws(() => pulmuLayouts({version:7,layouts:{}}),/Unsupported/);
  for (const patch of [{length:-1},{length:1.5},{calls:3},{votes:0},{votes:18.5}])
    assert.throws(() => pulmuLayouts({version:1,layouts:{[id]:{...result.layouts[id],...patch}}}),/Invalid/);
});

test("DLL pack ranges exclude known gaps and preserve overlapping code and aligned bodies", async () => {
  const entries = [[16,16],[20,3],[40,3],[64,3]].map(([rva,span]) => ({
    fn:{rva,span,preferred:true},source:new Uint8Array(span),body:{wasm:moduleBytes},
  }));
  // 26 is inside the first body even after the shorter body at 20.
  // 43 falls exactly at a body end and has its own unbundled path.
  const functions = [12,16,20,26,40,43,48,64,72].map(rva => ({rva}));
  const {ranges,data,digest,size} = encodePulmuPack([{key:"test",entries,functions}]);
  assert.deepEqual(ranges,[
    {key:"test",start:16,end:43,first:4,count:3},
    {key:"test",start:64,end:67,first:76,count:1},
  ]);
  const images = {test:ranges.map(({start,end,first,count}) => [start,end,0,first,count])};
  let reads = 0;
  const packs = createPulmuPacks({images,files:[{name:"test.bin",digest,size}]}, () => {
    ++reads;
    return new Response(data);
  });
  for (const rva of [12,43,48,63,72]) assert.equal(await packs.find("test",rva,true),undefined);
  assert.equal(reads,0);
  for (const {fn} of entries) assert.equal((await packs.find("test",fn.rva)).source.length,fn.span);
  assert.equal((await packs.find("test",21,true)).rva,20);
  assert.equal((await packs.find("test",26,true)).rva,16);
  assert.equal(await packs.find("test",26),undefined);
  assert.equal(await packs.find("test",32,true),undefined);
  assert.equal((await packs.find("test",66,true)).rva,64);
  assert.equal(reads,1);
});

test("lazy DLL packs validate payload bytes, deduplicate and respect half-open ranges", async () => {
  const {manifest,data} = testPack();
  let fetches = 0;
  const packs = createPulmuPacks(manifest, name => {
    assert.equal(name,"test.bin");
    ++fetches;
    return new Response(data);
  });
  for (const [key,rva] of [["foreign",0x10f0],["test",0x2013],["test",0xfff]])
    assert.equal(await packs.find(key,rva),undefined);
  assert.equal(fetches,0);
  const [a,b] = await Promise.all([packs.find("test",0x10f0),packs.find("test",0x10f0)]);
  assert.deepEqual(a.source,dllBytes);
  assert.ok(await a.compile() instanceof WebAssembly.Module);
  assert.equal(await a.compile(),await b.compile());
  assert.deepEqual([a.foldedLoops,a.unrolledLoops],[1,2]);
  assert.equal((await packs.find("test",0x10f2,true)).rva,0x10f0);
  assert.equal(await packs.find("test",0x10f3,true),undefined);
  assert.equal(await packs.find("test",0x10f2),undefined);
  assert.equal(fetches,1);
  const wrong = Buffer.from(data);
  wrong[8] ^= 1;
  for (const failed of [() => new Response(wrong),() => new Response(null,{status:404}),() => Promise.reject(Error("offline"))])
    assert.equal(await createPulmuPacks(manifest,failed).find("test",0x10f0),undefined);
});

test("one verified index answers misses and serves preferred DLL entries without reading the other bodies", async () => {
  const entries = [0x1000,0x10f0,0x2010].map(rva => ({
    fn:{rva,span:3,preferred:rva === 0x10f0},source:dllBytes,
    body:{wasm:moduleBytes},foldedLoops:0,unrolledLoops:0,
  }));
  const pack = encodePulmuPack([{key:image.key,entries}]);
  const {start,end,first,count} = pack.ranges[0];
  const files = [{name:"index",extra:1,digest:pack.digest,size:pack.size},
    {name:"others",digest:pack.extra.digest,size:pack.extra.size}];
  assert.equal(pack.size,4+count*24+3+moduleBytes.length+48+4);
  assert.equal(pack.extra.size,4+2*(3+moduleBytes.length));
  for (const broken of [false,true]) {
    const calls = [];
    const packs = createPulmuPacks({files,images:{test:[[start,end,0,first,count]]}}, name => {
      calls.push(name);
      return new Response(name === "index" ? pack.data : broken ? pack.data : pack.extra.data);
    });
    const get = rva => packs.find(image.key,rva);
    assert.equal(await get(0x1002),undefined);
    const firstUse = await get(0x10f0);
    assert.ok(await firstUse.compile() instanceof WebAssembly.Module);
    assert.deepEqual(calls,["index"]);
    const [a,b] = await Promise.all([get(0x1000),get(0x2010)]);
    if (broken) assert.deepEqual([a,b],[undefined,undefined]);
    else {
      assert.ok(await a.compile() instanceof WebAssembly.Module && await b.compile() instanceof WebAssembly.Module);
      assert.notEqual(await a.compile(),await firstUse.compile());
      assert.equal((await packs.find("test",0x1001,true)).rva,0x1000);
    }
    assert.equal(await firstUse.compile(),await (await get(0x10f0)).compile());
    assert.deepEqual(calls,["index","others"]);
  }
});

test("supplementary gzip members share concurrent reads and enforce their individual range and digest", async () => {
  const entries = [0x1000,0x10f0,0x2010].map((rva,i) => ({
    fn:{rva,span:3},source:Buffer.from([i,2,3]),
    body:{wasm:moduleBytes},foldedLoops:i,unrolledLoops:0,
  }));
  // The body exceeds this chunk target. It must stay in one piece.
  const pack = encodePulmuPack([{key:image.key,entries}],8);
  const {start,end,first,count} = pack.ranges[0], extra = pack.extra.data;
  const files = [{name:"index",extra:1,digest:pack.digest,size:pack.size},
    {name:"rest",compressed:extra.length,digest:pack.extra.digest,size:pack.extra.size}];
  for (const mode of ["partial","whole","changed","wrong range","truncated"]) {
    const requests = [], reads = [];
    const packs = createPulmuPacks({files,images:{test:[[start,end,0,first,count]]}}, (name,options) => {
      if (name === "index") return new Response(pack.data);
      const [from,to] = options.headers.Range.slice(6).split("-").map(Number);
      requests.push([from,to]);
      if (mode === "whole") return new Response(extra);
      const bytes = Buffer.from(extra.subarray(from,to+1));
      if (mode === "changed") bytes[9] ^= 1;
      const last = mode === "wrong range" ? to+1 : to;
      return new Response(mode === "truncated" ? bytes.subarray(1) : bytes,
        {status:206,headers:{"Content-Range":"bytes "+from+"-"+last+"/"+extra.length}});
    },e=>reads.push(e));
    const results = await Promise.all([1,0,2,1].map(i=>packs.find(image.key,entries[i].fn.rva)));
    assert.equal(requests.length,mode === "whole" ? 1 : 3);
    if (mode === "partial" || mode === "whole") {
      assert.deepEqual(results.map(r=>r.source[0]),[1,0,2,1]);
      assert.equal(await results[0].compile(),await results[3].compile());
      assert.equal(reads.filter(e=>e.extra).length,3);
      assert.equal(reads.reduce((n,e)=>n+e.compressed,0),pack.data.length+extra.length);
      assert.equal(reads.reduce((n,e)=>n+e.size,0),pack.size+pack.extra.size);
      assert.ok(requests[0][0] > 0 && requests[0][1] < extra.length-1);
    } else {
      assert.ok(results.every(r=>r === undefined));
      assert.equal(reads.length,1);
    }
  }
});

function workerPool(cores = 8, guestLoad = () => 0, onJob, maxWorkers, awaitReady = false, reportReady = false) {
  const workers = [], sent = [], results = [];
  const compiler = createPulmuCompiler(() => {
    const worker = {
      postMessage(msg) { sent.push({worker, msg}); },
      terminate() { this.stopped = true; },
    };
    workers.push(worker);
    return worker;
  }, {cores, guestLoad, measure:true, onJob, maxWorkers, awaitReady, reportReady});
  function compile(rva, options, receive = value => results.push(value)) {
    return compiler({kind:"pulmuPageCompile", key:image.key, bytes:new Uint8Array([9,1,2,3,4]),
      reason:"startup", tier:"tier1", rva, ...options}, receive);
  }
  function reply(index, changes) {
    const {worker, msg} = sent[index];
    worker.onmessage({data:{id:msg.id, module, tier:msg.tier ?? "tier1", ...changes,
      metrics:{wasmBytes:0,browserMs:0,timings:{},...changes?.metrics}}});
  }
  return {workers,sent,results,compile,reply,compiler};
}

test("path demand preserves cold boundaries and clips borrowed pages and labels",()=>{
  const roots=Array.from({length:8},(_,i)=>BigInt(i*4096));
  const selected=[0n,4096n,32768n,4097n,8192n].map(pc=>({pc}));
  const full=extendBoundaries(roots,selected);
  assert.deepEqual(full.roots,[...roots,4097n]);
  assert.equal(full.pairCount,roots.length);
  assert.deepEqual(full.rows.map(r=>r.pc),[0n,4096n,4097n,8192n]);
  const many=Array.from({length:127},(_,i)=>BigInt(i));
  const limit=extendBoundaries(many,selected);
  assert.deepEqual(limit.roots,[...many,4096n]);
  assert.equal(limit.pairCount,127);
  assert.deepEqual(limit.rows.map(r=>r.pc),[0n,4096n]);
  assert.equal(extendBoundaries(limit.roots,selected).pairCount,0);
});

test("path demand expands only strong observed links to two more owners",()=>{
  const first={pc:1n,visits:40000,target:2n,peer:3n};
  const second={pc:2n,visits:50000,target:0n};
  const rows=new Map([[1n,first],[2n,second],[5n,{pc:5n,visits:9999,target:6n}]]);
  const probes=[];
  expandTransfers(rows,first,second,pc=>{
    probes.push(pc);
    if (pc===0n) return false;
    rows.set(pc,{pc,visits:39000,peer:pc+1n});
    return true;
  });
  assert.deepEqual(probes,[0n,3n,4n]);
  const selected=[first,second,rows.get(4n),rows.get(5n),rows.get(3n)];
  assert.equal(orderTransfers(selected,new Set([1n,2n,5n])),3);
  assert.deepEqual(selected.map(row=>row.pc),[1n,2n,5n,4n,3n]);
  assert.equal(orderTransfers(selected,rows),0);
  const cold=[];
  expandTransfers(rows,first,second,pc=>{ cold.push(pc); return false; });
  assert.deepEqual(cold,[0n]);
  for (let i=10n;i<32n;++i) rows.set(i,{pc:i,visits:45000,target:i+64n});
  const missing=new Set();
  expandTransfers(rows,first,second,pc=>{ missing.add(pc); return false; });
  assert.equal(missing.size,8);
});

test("private path demand discounts side exits, queue delay and repairs",()=>{
  const client=createPulmuPageClient(new Int32Array(new SharedArrayBuffer(8192)),()=>{},"paths");
  assert.equal(client.hotPaths,true);
  assert.equal(client.promotions,false);
  const demand=new TransferDemand();
  const a={word:2<<20,visits:30000,branch:0}, b={word:1<<20,visits:21000,branch:0};
  const other={word:0,visits:1000000,branch:0};
  const plan=()=>demand.path(a,b,[other,a,b],12);
  const first=plan();
  assert.deepEqual(first.selected,[a,b,other]);
  assert(first.forecast.savedMs>first.forecast.costMs);
  assert(demand.path(a,b,[a,b],0).forecast.savedMs<first.forecast.savedMs);
  b.branch=b.visits*1.5;
  assert(plan().forecast.savedMs<first.forecast.savedMs);
  b.branch=0;
  demand.settle(1,0.2,10,first.blocks);
  assert(plan().forecast.costMs>first.forecast.costMs);
  demand.recover(2);
  assert.equal(plan(),undefined);
  b.visits=200;
  assert.equal(plan(),undefined);
});

test("profile misses distinguish edges, page sets, label order and branch changes",()=>{
  const site={pc:3,peer:12,pages:[[4096,"one"],[0,"two"]],shape:21,bias:6};
  const file={...site,pages:[...site.pages].reverse(),at:1};
  const owner={channel:{prior:()=>[file]}};
  const stats={passOtherEdge:0,passOtherPages:0,passOtherLabels:0,passOtherBias:0};
  assert.equal(priorPass(owner,site,stats),file);
  for (const fields of [{pc:2},{pages:[[0,"two"],[4096,"changed"]],shape:7},{shape:7,bias:9},{bias:8}]) {
    const changed={...site,...fields};
    assert(!priorPass(owner,changed,stats));
    assert(!priorPass(owner,changed));
  }
  owner.choices=new Map([["3/12",{...site,bias:10}]]);
  assert(!priorPass(owner,site,stats));
  assert(!priorPass({},site,stats));
  assert.deepEqual(Object.values(stats),[1,1,1,1]);
});

test("private feedback applies to the same code, labels and direction and forgets expired assumptions",()=>{
  const home={channel:{key:"first"}},other={channel:{key:"second"}};
  const site=(base,taken=7,labels=[1n,4096n],reverse=false)=>{
    const entries=[[base,home],[base+4096n,other]];
    return passSite(base+1n,base+4096n,new Map(reverse?entries.reverse():entries),
      labels.map(label=>base+label),{visits:8,branch:8+taken});
  };
  const demand=new PassDemand(), roots=[1n,4096n];
  const visits=40000, first={word:3<<20,visits,size:6}, second={...first,target:1n};
  const path=new TransferDemand().path(first,second,[first,second],8,500,true);
  const input={path,visits,interval:500,roots,callLoop:true,rows:new Map([[1n,first],[4096n,second]])};
  const bid=demand.choose(input);
  assert.equal(bid.passPlan.budget,"bounded");
  const result={selection:{budget:"bounded",applied:"resident",facts:47},compileMs:0.6};
  const delivery=demand.delivery(bid,result,20,0.125);
  const receipt=passReceipt(0n,site(0n),bid,result,delivery,0.25);
  const measured={before:10,after:6,work:250000};
  const win=recordPass(home,receipt,"trial",measured);
  assert.equal(win.netMs,0.625);
  assert.equal(win.workerMs,0.6);
  assert.equal(recordPass(home,receipt,"trial",measured),undefined);
  assert.equal(priorPass(home,site(0x140000000n,8,undefined,true)),win);
  assert(!priorPass(home,site(0n,5)));
  assert(!priorPass(home,site(0n,0)));
  assert(!priorPass(home,site(0n,7,[1n,4096n,512n])));
  other.channel.key="different";
  assert(!priorPass(home,site(0n)));
  other.channel.key="second";
  const choose=(row,visits=input.visits)=>demand.choose({...input,visits,prior:row});
  const normal=choose(), paid=choose(win);
  assert.deepEqual(paid.forecast,{...normal.forecast,paid:true});
  for(const override of [{work:1},{netMs:0},{losses:2},{budget:"extended"}])
    assert.equal(choose({...win,...override}).forecast.paid,undefined);
  const loss=recordPass(home,receipt,"guard",{recoveryMs:2});
  assert.equal(loss.netMs,-1.375);
  assert.equal(priorPass(home,site(0n)),loss);
  assert.equal(choose(loss).passPlan.budget,"path");
  assert.equal(choose(loss,2*visits).passPlan.budget,"bounded");
  assert(!recordPass(home,receipt,"trial",measured));
  for(const reason of ["slower","guard","prefix","split"]) {
    const prior={...loss,reason,budget:"path",applied:"path"};
    assert(!demand.choose({...input,callLoop:false,longMode:true,prior}));
    assert(demand.choose({...input,callLoop:false,longMode:true,prior,visits:2*visits}));
  }
  for(let pc=1;pc<=20;pc++) recordPass(home,{row:{...loss,pc}},"prefix");
  assert.equal(home.choices.size,16);
  assert(!priorPass(home,site(0n)));
});

test("direct ABI demand charges cold prefixes, queue delay and installation exactly once",()=>{
  const demand=new PassDemand();
  const input={entries:12000,visits:12000,blocks:8};
  const call=demand.call(input);
  assert.equal(call.extra,23);
  assert.equal(call.resume,0);
  assert.equal(call.horizon,36000);
  const strong=demand.call({...input,matching:18000});
  assert.equal(strong.extra,46);
  assert.equal(strong.resume,1);
  const half=demand.call({...input,continuation:6000,matching:3000});
  assert.equal(half.extra,34.5);
  assert.equal(demand.call({...input,visits:9000}).extra,11.5);
  for (const change of [{visits:4095},{visits:5000},{entries:11999},{blocks:0},
    {interval:10},{depth:8,interval:100},{entries:4096,visits:4096,depth:3}])
    assert(!demand.call({...input,...change}));
  const delayed=demand.call({...input,interval:500,depth:1,matching:12000});
  assert(delayed.left>0 && delayed.left<delayed.horizon);
  const result={compileMs:0.25,queueMs:8,wasmBytes:10000};
  const quote=demand.callDelivery(delayed,result,4000,0.025);
  assert.equal(quote.left,32000);
  assert.equal(quote.setupMs,0.25);
  assert.equal(quote.costMs,0.26);
  for(const spent of [-1,undefined,35999,36000])
    assert(!demand.callDelivery(delayed,result,spent));
  for(const change of [{compileMs:10},{wasmBytes:4000000}])
    assert(!demand.callDelivery(delayed,{...result,...change},0));
  const hit=demand.callDelivery(delayed,{...result,cache:true,compileMs:10},0);
  assert.equal(hit.workerMs,0);
  assert.equal(hit.setupMs,0.1);
  assert(!demand.delivery({...call,call:false},{},0));
  assert(!demand.callDelivery({...call,call:false},result,0));
  demand.installed(1);
  assert(demand.call(input).linkMs>call.linkMs);
});

test("a hot direct continuation can justify analysis without guessing a RET vote",()=>{
  const demand=new PassDemand(),visits=50000;
  for (const head of [4096n,0xfffffff6n]) {
    const to=0x10000n,site=BigInt.asUintN(32,head+10n);
    const first={pc:head,visits,size:4,word:1<<28|2<<20};
    const second={pc:to,visits:visits*2,size:32,word:5<<20};
    const next={pc:site,visits,size:4,word:1<<20};
    const path=new TransferDemand().path(first,second,[first,second,next],8,0,true);
    const rows=new Map(path.selected.map(row=>[row.pc,row]));
    const roots=[...rows.keys()];
    const callee=pc=>pc===site?to:undefined;
    const job={path,roots,rows,visits,callee};
    const bid=demand.choose(job);
    assert.equal(bid.returns,0);
    assert.equal(bid.passPlan.reason,"direct-continuation");
    assert.equal(bid.passPlan.budget,"extended");
    assert(bid.extra>0);
    assert.equal(second.target,undefined);
    const result={selection:{applied:"path"},compileMs:0.5};
    assert.equal(demand.delivery(bid,result,0).extra,0);
    for(const change of [{callee:undefined},{callee:()=>to+1n},{longMode:true},
      {roots:[head,to]},{roots:[head,to,site+4096n]},
      {prior:{budget:"extended",visits,reason:"slower"}}])
      assert.equal(demand.choose({...job,...change}).passPlan.budget,"path");
    next.visits=visits/2;
    assert(demand.choose(job).extra<bid.extra);
    next.visits=visits/4-1;
    assert.equal(demand.choose(job).passPlan.budget,"path");
    next.visits=visits;
    first.word=0;
    assert.equal(demand.choose(job).passPlan.budget,"path");
    first.word=1<<28;
    // A sampled RET always takes precedence and does not inspect bytes.
    second.target=site;
    assert.equal(demand.choose({...job,callee:()=>assert.fail()}).passPlan.reason,"weighted-return");
  }
});

test("automatic promotion prices the marginal pass against remaining work, competition and the incumbent",()=>{
  const bid=new PassDemand();
  const roots=[0n,16n],visits=100000;
  const records=[{word:3<<20,visits,size:6},{word:4<<20,visits,size:8}];
  const path=new TransferDemand().path(...records,records,8,500,true);
  const rows=new Map(roots.map((pc,i)=>[pc,records[i]]));
  const input={path,visits,interval:500,roots,rows};
  const plain=bid.choose(input);
  assert.equal(plain.passPlan.budget,"path");
  assert.equal(plain.extra,0);
  assert.equal(plain.costMs,plain.linkMs);
  assert(plain.left<plain.horizon);
  assert(!bid.choose({...input,incumbent:plain.base}));
  assert(!bid.choose({...input,visits:1}));
  const caller={...input,callLoop:true};
  rows.get(16n).target=0n;
  const resident=bid.choose(caller);
  assert.equal(resident.passPlan.budget,"bounded");
  assert(resident.extra>0);
  rows.get(0n).target=16n;
  const nested=bid.choose(caller);
  assert.equal(nested.passPlan.budget,"extended");
  assert.equal(bid.choose({...input,longMode:true}).passPlan.budget,"path");
  const internal=bid.choose({...caller,internal:true});
  assert.equal(internal.base,0);
  assert(internal.extra>0);
  const busy=bid.choose({...caller,depth:6});
  assert(busy.left<nested.left && busy.costMs>nested.costMs);
  assert(!bid.choose({...caller,depth:6,visits:4096,interval:20}));
  assert.equal(bid.choose({...caller,visits:10000,depth:6,interval:160}).passPlan.budget,"path");
  // Queue time is concurrent. A completed visit, estimated delay and
  // the worker's CPU time cannot all debit the same work.
  const result={selection:{applied:"feasible"},compileMs:7,queueMs:200};
  const offer=bid.delivery(nested,result,100,0.2);
  assert.equal(offer.extra,nested.extra);
  assert.equal(offer.left,nested.horizon-100);
  assert.equal(offer.setupMs,0.2+nested.linkMs);
  assert.equal(bid.delivery(nested,{...result,selection:{applied:"path"}},0).extra,0);
  assert(!bid.delivery(nested,result,nested.horizon));
  assert(!bid.delivery(nested,result,-1));
  assert(!bid.delivery(nested,{compileMs:4},0));
  assert.equal(bid.delivery(busy,result,100,0).setupMs,busy.linkMs+7*busy.contended);
  assert.equal(bid.delivery(busy,{...result,cache:true},100,0).setupMs,busy.linkMs);
  const loop={advice:Uint32Array.of(4<<20),size:11,taken:90000,visits};
  const choose=loop=>bid.choose({longMode:true,roots:[0n],loop,visits:loop.taken});
  assert.equal(choose(loop).passPlan.budget,"loop");
  assert(!choose({...loop,taken:1}));
  assert(!choose({...loop,taken:900}));
});

test("a path's measured time limits both installation and replacement credit",()=>{
  const a={word:0,visits:100000,branch:0}, b={...a}, rows=[a,b];
  const demand=new TransferDemand(), layout={frameInputs:8,frameOutputs:8};
  const plan=ns=>demand.path(a,b,rows,10,ns);
  const fallback=plan(0);
  for(const bad of [undefined,NaN,Infinity,-1]) assert.deepEqual(plan(bad).forecast,fallback.forecast);
  assert.equal(plan(0.01),undefined);
  const short=plan(100),long=plan(5000);
  assert(short.forecast.savedMs < short.remaining*10e-6);
  assert(long.forecast.savedMs < fallback.forecast.savedMs*3);
  assert(demand.install(fallback,26,layout,4,0));
  assert(!demand.install(short,26,layout,4,0));
  assert(demand.install(long,26,layout,10,0));
  assert(!demand.install(long,26,layout,10,long.remaining-1));
  const owners=new Map([0n,4096n].map(pc=>[pc,{run(){},observer:{inputs:4,outputs:4}}]));
  const lookup=pc=>owners.get(pc);
  const route=(links)=>({head:0n,closed:true,spine:links.length,
    blocks:links.map(([pc,next])=>({pc,next,arm:0,checks:0}))});
  const price=links=>pricePath(route(links),lookup,layout,0n,4096n,1,undefined,100);
  const prefix={...price([[0n,4096n]]),bytes:1024,source:lookup(0n)};
  assert.equal(replacePath(prefix,100,0.001,1024),undefined);
  assert.deepEqual(replacePath(prefix,100000,0.001,1024),[]);
  owners.set(0n,{proposal:prefix});
  const larger=price([[0n,4096n],[4096n,0n]]);
  assert(prefix.gain>0 && prefix.gain<larger.gain && larger.gain<10);
  assert.equal(replacePath(larger,100000,0.5,2048),undefined);
  assert.deepEqual(replacePath(larger,100000,0.001,2048),[prefix]);
});

test("late paths must pay for actual frame transfers and the remaining visits",()=>{
  const a={word:0,visits:100000,branch:0}, b={...a};
  const d=new TransferDemand();
  const plan=d.path(a,b,[a,b],10);
  const good={frameInputs:10,frameOutputs:7};
  assert(d.install(plan,36,good,0.6,0));
  assert(!d.install(plan,36,good,0.6,plan.remaining-2));
  assert(!d.install(plan,36,good,30,0));
  assert(!d.install(plan,36,{frameInputs:48,frameOutputs:25},0.6,0));
  assert(!d.install(plan,36,good,0.6,-1));
  assert(!d.install(plan,36,undefined,0.6,0));
});

test("price observed cross-module paths against compile, installation and recovery cost", () => {
  const demand = new TransferDemand();
  const a = {visits:100000, branch:0}, b = {visits:60000, branch:0};
  const cold = {visits:10, branch:0};
  const hot = {visits:40000, branch:0};
  const rows = [hot, b, cold, a];
  assert.equal(demand.forecast(cold, b, rows), undefined);
  const offer = () => demand.forecast(a, b, rows);
  const first = offer();
  assert.deepEqual(first.selected, [a,b,hot]);
  assert(first.forecast.savedMs > first.forecast.costMs);
  hot.branch = hot.visits * 1.5;
  assert(offer().forecast.savedMs < first.forecast.savedMs);
  hot.branch = 0;
  demand.complete(0, 20, 3);
  assert.deepEqual(offer(), first);
  demand.complete(1.0, 0.5, 3);
  assert(offer().forecast.costMs > first.forecast.costMs);
  demand.recover(1);
  assert(offer().forecast.costMs > first.forecast.costMs + 0.9);
  const reduced = offer().forecast.costMs;
  assert(offer().forecast.costMs < reduced);
  assert.equal(demand.forecast({...a,visits:0}, b, rows), undefined);
});

test("the baseline budget adapts to fresh work, measured setup costs and expiring queue pressure", () => {
  let time=0;
  const stats={queueMs:0,advanced:0,deferred:0,priced:0,expectedCostMs:0,expectedSavingsMs:0};
  const demand=new BaselineDemand(stats,()=>time);
  const region={}, replacement={};
  const price=(offset,visits,scope=region,pending=0,limit=4096)=>
    demand.goal(scope,offset,visits,visits,8,Math.min(limit,2048),limit,pending);
  assert.equal(price(0,1024),2048);
  const sample={starts:[0,1,2,3],elapsed:0.25,queueMs:0};
  demand.complete(sample,0.05);
  assert.equal(price(0,128,region,0,192),192);
  assert.equal(price(0,256),2048);
  time=0.5;
  assert.equal(price(0,512),512);
  assert.equal(price(0,512,replacement),2048);
  assert.equal(price(0,256),2048); // visits reset by eviction
  time=1;
  assert.equal(price(0,512),512);
  const forecast=demand.forecast(region,[0,128,0]);
  assert.equal(forecast.costMs,0.15*Math.sqrt(3));
  assert.equal(forecast.savedMs,512*6*8*16e-6);
  assert.equal(demand.forecast(region,[0]),undefined);
  assert.equal(price(1,512),2048);
  time+=800;
  assert.equal(price(1,2048),4096);
  demand.complete({...sample,queueMs:12},0.05);
  demand.complete({...sample,cache:"joined",elapsed:0},0);
  assert.equal(price(2,512),2048);
  assert.equal(price(2,1024),4096);
  time+=40;
  assert.equal(price(2,4096),2048);
  assert.equal(price(2,512),2048);
  assert.equal(price(2,1024),1024);
  assert.equal(price(3,512),2048);
  assert.equal(price(3,1024,region,3),4096);
  assert.equal(stats.advanced,3);
  assert.equal(stats.deferred,1);
  assert.equal(stats.queueMs,12);
  assert.equal(stats.priced,1);
  assert.equal(stats.expectedCostMs,forecast.costMs);
  assert.equal(stats.expectedSavingsMs,forecast.savedMs);
});

test("queued baseline clients receive a worker wait estimate and release pending credits", () => {
  const {compiler,reply,sent}=workerPool(2), results=[];
  const broker=createPulmuBaselineBroker(compiler,(_worker,response)=>client.receive(response));
  const worker={};
  const client=createPulmuBaselineClient(request=>broker.handle(worker,request));
  function schedule(id) {
    const bytes=new Uint8Array(4096);
    bytes[0]=id;
    return client({bytes,entries:[0],installed:[],hints:Uint32Array.of(0),
      longMode:true,maximum:2n,shared:2,queueTime:true},r=>results.push(r));
  }
  schedule(1);
  schedule(2);
  const cancelled=schedule(3);
  assert.equal(client.depth(),3);
  cancelled.cancel();
  assert.equal(client.depth(),2);
  assert.equal(sent.length,1);
  reply(0,{elapsed:2,starts:[0]});
  assert.equal(client.depth(),1);
  reply(1,{elapsed:1,starts:[0]});
  assert.equal(client.depth(),0);
  assert.equal(results.length,2);
  assert(results.every(r=>Number.isFinite(r.queueMs) && r.queueMs>=0));
});

test("a compiler cap bounds concurrent work without exhausting the guest CPU reserve", () => {
  for (const limit of [1,2,4]) {
    const {workers,compile,sent,reply,results}=workerPool(12,()=>0,undefined,limit);
    for (let i=0;i<32;i++) compile(i);
    for (let i=0;i<32;i++) {
      assert(sent.length-i<=limit);
      reply(i);
    }
    assert.equal(workers.length,limit);
    assert.equal(results.length,32);
    assert(results.every(r=>r.metrics.parallel<=limit));
  }
  for (const limit of [0,-1,NaN,2.5]) assert.throws(()=>workerPool(4,()=>0,undefined,limit),RangeError);
});

test("idle compilers keep page affinity without blocking a second request for the same input", () => {
  const {compile,sent,reply}=workerPool(6);
  function page(rva,inputHash,tier="tier1") {
    compile(rva,{kind:"pulmuPageCompile",inputHash,tier,reason:tier==="tier1"?"hot":"promote"});
  }
  page(0,41);
  page(1,42);
  assert.notEqual(sent[0].worker,sent[1].worker);
  reply(0); reply(1);
  page(2,42,"tier2");
  assert.equal(sent[2].worker,sent[1].worker);
  page(3,42);
  assert.equal(sent[3].worker,sent[0].worker);
  reply(2); reply(3);
});

test("compiler inputs require an acknowledged exact window and recover from a dropped reference", () => {
  const jobs=[],{compile,sent,reply}=workerPool(4,()=>0,event=>jobs.push(event),1);
  const bytes=new Uint8Array(4110), cache=[];
  function request(rva,changes={}) {
    compile(rva,{kind:"pulmuPageCompile",bytes,inputHash:27,reason:"hot",tier:"tier1",...changes});
  }
  function accept(index,expected) {
    const data=structuredClone(sent[index].msg);
    const ack=resolvePulmuInput(cache,data);
    assert(!ack.missingInput);
    assert.equal(data.bytes.at(-1),expected);
    reply(index,ack);
  }
  request(0);
  reply(0); // A worker that does not support retention.
  request(1);
  assert(sent[1].msg.bytes);
  bytes[4109]=1;
  accept(1,0);
  request(2);
  assert(sent[2].msg.bytes); // Same hash and prefix, changed lookahead.
  accept(2,1);
  request(3,{tier:"tier2",reason:"promote",longMode:false});
  assert.equal(sent[3].msg.bytes,undefined);
  assert.equal(sent[3].msg.inputId,sent[2].msg.id);
  accept(3,1);
  assert.equal(jobs.at(-1).metrics.referencedInputBytes,4110);
  assert.equal(jobs.at(-1).sourceBytes,4110);
  request(4);
  bytes[4109]=2;
  cache.length=0;
  const miss=resolvePulmuInput(cache,structuredClone(sent[4].msg));
  assert(miss.missingInput);
  reply(4,miss);
  assert.equal(sent[5].msg.inputId,undefined);
  accept(5,1);
  assert.equal(jobs.length,5);
  assert.equal(jobs.at(-1).metrics.referencedInputBytes,undefined);
  // Supersede the same slot and reject an old message even if the
  // worker still holds a window with the same hash and length.
  assert(resolvePulmuInput(cache,structuredClone(sent[4].msg)).missingInput);
  request(5,{bytes:bytes.subarray(0,4096)});
  assert.equal(sent[6].msg.bytes.length,4096);
  accept(6,0);
  request(6,{bytes:new Uint8Array(8192),windows:[{delta:0n,length:8192}],edges:[]});
  assert.equal(sent[7].msg.inputSlot,undefined);
  reply(7);
  assert.equal(jobs.length,7);
});

test("baseline and page notifications share one ordered wakeup without leaking across workers", async () => {
  const notify=createPulmuNotifications();
  const broker=createPulmuBaselineBroker(undefined,notify);
  function endpoint() {
    const messages=[];
    return {jitNotifications:new Int32Array(new SharedArrayBuffer(4)),messages,
      postMessage(msg) { messages.push(structuredClone(msg)); }};
  }
  const a=endpoint(), b=endpoint(), bytes=new Uint8Array(4110);
  notify(a,{kind:"pulmuPages",id:1,bytes});
  broker.handle(a,{id:2});
  notify(a,{kind:"pulmuPages",id:3,bytes});
  broker.handle(b,{id:4});
  assert.equal(a.jitNotifications[0],0);
  await Promise.resolve();
  assert.equal(a.jitNotifications[0],1);
  assert.equal(a.messages.length,1);
  const [{kind,items}]=a.messages;
  assert.equal(kind,"pulmuBatch");
  assert.deepEqual(items.map(i=>i.id),[1,2,3]);
  assert.equal(items[1].kind,"pulmuBaseline");
  assert.equal(items[0].bytes,items[2].bytes,"clone the snapshot once");
  assert.equal(b.messages[0].id,4);
  assert.equal(b.jitNotifications[0],1);
  for (let i=0;i<17;i++) broker.handle(a,{id:10+i});
  assert.equal(a.messages[1].items.length,16);
  broker.close(b);
  const old=b.jitNotifications;
  notify(b,{id:5});
  b.jitNotifications=new Int32Array(new SharedArrayBuffer(4));
  notify(b,{id:6});
  await Promise.resolve();
  assert.equal(a.messages[2].id,26);
  assert.equal(a.jitNotifications[0],3);
  assert.deepEqual(b.messages.map(m=>m.id),[4,6]);
  assert.equal(old[0],1);
  assert.equal(b.jitNotifications[0],1);
  notify(a,{id:27});
  broker.close(a);
  await Promise.resolve();
  assert.equal(a.jitNotifications[0],3);
  const broken=endpoint();
  broken.postMessage=()=>{throw Error("port closed")};
  assert.throws(()=>createPulmuBaselineBroker().handle(broken,{id:1}),/port closed/);
  assert.equal(broken.jitNotifications[0],0);
});

test("fresh samples supersede restored weights and productive Tier 2 trials order baseline replay", () => {
  const profiles=createPulmuHistory("test");
  const page={entries:new Map(),hot:new Map()};
  const record={used:Date.now(),version:"test",starts:[0,4],edges:[],groups:[],
    roots:[{pc:0,work:1024},{pc:4,work:980,before:3,after:1}],
    weights:[[0,1024,2,0,240,256,-1,-1],[4,980,2,0,30,32,6,4],
      [3,100,256,1,1,1,-1,-1],[12,10,2,0,15,12,-1,-1],[14,1,1,0,0,1,4096,0],
      [16,1,1,1,1,256,-1,1],undefined,[2,3],["0",7,1,0,0,0,-1,-1]]};
  profiles.restore(page,record);
  assert.deepEqual(profiles.baseline(page).entries,[4,0]);
  const hints=Uint32Array.of(0,4,0x1006004);
  const weights=profiles.weights(page,hints);
  assert.equal(weights.length,2);
  assert.equal(weights[1]>>49n,32n);
  assert.equal(profiles.weights(page,Uint32Array.of(0x1006008))[1]>>35n,0n);
  const latest=12n<<12n | 2n<<26n | 1n<<35n | 12n<<49n;
  profiles.record(page,{tier:1,weights:BigUint64Array.of(latest)},{});
  assert.equal(profiles.weights(page,hints)[0],latest);
  profiles.restore(page,record);
  assert.equal(profiles.weights(page,hints)[0],latest);
  for(const changes of [{used:Date.now()-9*86400000},{version:"other"},{weights:Array(129).fill(record.weights[0])}]) {
    const cold={entries:new Map(),hot:new Map()};
    profiles.restore(cold,{...record,...changes});
    assert.equal(profiles.weights(cold,hints),undefined);
  }
});

test("page promotions merge independent block weights once and reject mismatched indirect leaders", () => {
  const row=(pc,n,taken,samples,size=2,slow=0)=>BigInt(pc) | BigInt(n)<<12n | BigInt(size)<<26n |
    BigInt(slow)<<34n | BigInt(taken)<<35n | BigInt(samples)<<49n;
  for (const lead of [18,24,undefined]) {
    const jobs=[],offers=[];
    const registry=createPulmuPageRegistry({compile:m=>jobs.push(m),
      notify:(client,m)=>client.receive(structuredClone(m))});
    function subscribe(change=0,shared=2,longMode=true) {
      const client=createPulmuPageClient(registry.index,m=>registry.handle(client,structuredClone(m)));
      const bytes=new Uint8Array(4110);
      bytes[4109]=change;
      return client.observe(bytes,longMode,2n,a=>offers.push(a),shared);
    }
    const a=subscribe();
    const send=(ch,weights,target)=>ch.publish({tier:1,starts:[0,8],module,
      indirect:target===undefined?undefined:Uint32Array.of(0x100a000|target),
      weights:BigUint64Array.from(weights),sites:Uint32Array.of(8<<12|10)});
    send(a,[row(0,12000,12000,12000),row(8,32,30,32),row(16,88,4,8),row(20,32,0,0)|1n<<63n],18);
    const b=subscribe();
    assert.equal(offers.length,1);
    assert(!("weights" in offers[0] || "sites" in offers[0]));
    send(a,[row(8,32,30,32),row(0,1,0,1)],24);
    send(b,[row(0,12000,0,12000,2,1),row(8,24,19,24),row(16,99,6,9,3),row(21,30,30,10)],lead);
    for(const other of [subscribe(1),subscribe(0,1),subscribe(0,2,false)])
      send(other,[row(8,1024,1024,1024)],18);
    a.promote(0,Uint32Array.of(0,8,0x100a012));
    assert.equal(jobs.length,1);
    assert.deepEqual(jobs[0].weights,BigUint64Array.of(row(0,16383,8192,16383,2,1),
      lead===18?row(8,56,49,56):row(8,56,0,0),row(16,88,4,8)));
    assert.deepEqual(jobs[0].entries,[0]);
  }
});

test("promotion reads only local baseline summaries, and carries compile cost and failed guards once",()=>{
  const normal=0x14203000, second=0x40104008;
  function artifact(words,version=1,twice=false) {
    const payload=Buffer.alloc(16+words.length*4);
    payload.set([0,14+words.length*4,12]);
    payload.write("pulmu:advice",3);
    payload[15]=version;
    words.forEach((v,i)=>payload.writeUInt32LE(v,i*4+16));
    return new WebAssembly.Module(Buffer.concat(twice?[moduleBytes,payload,payload]:[moduleBytes,payload]));
  }
  for (const [body,valid] of [[artifact([normal,second,second,0x8000200a,0x2020]),true],
    [artifact([normal,second],2),false],[artifact([normal],1,true),false],[module,false]]) {
    const plans=[];
    const registry=createPulmuPageRegistry({compile:req=>plans.push(req),notify:(c,m)=>c.receive(structuredClone(m))});
    const client=createPulmuPageClient(registry.index,m=>registry.handle(client,structuredClone(m)));
    const a=client.observe(new Uint8Array(4096),true,2n,()=>{},2);
    a.publish({tier:1,module:body,starts:[0,8,10],compileMs:2.5});
    a.feedback({pc:8,reason:"split"});
    a.promote(0,Uint32Array.of(0,8),undefined,8);
    assert.equal(plans.length,1);
    assert.deepEqual(plans[0].forecast,{costMs:2.5,savedMs:0});
    assert.deepEqual(plans[0].advice,valid?Uint32Array.of(normal,second|0x80000000):undefined);
    const bytes=new Uint8Array(4096);
    bytes[4095]=1;
    const b=client.observe(bytes,true,2n,()=>{},2);
    b.publish({tier:1,module:body,starts:[0,8],compileMs:5});
    b.promote(0,undefined,{costMs:1,savedMs:3});
    assert.deepEqual(plans[1].forecast,{costMs:1,savedMs:3});
    assert.deepEqual(plans[1].advice,valid?Uint32Array.of(normal,second):undefined);
  }
});

test("promotion votes require matching published boundaries and skip failed or unrelated blocks",()=>{
  function artifact(words) {
    const payload=Buffer.alloc(16+words.length*4);
    payload.set([0,14+words.length*4,12]);
    payload.write("pulmu:advice",3);
    payload[15]=1;
    words.forEach((v,i)=>payload.writeUInt32LE(v,i*4+16));
    return new WebAssembly.Module(Buffer.concat([moduleBytes,payload]));
  }
  const row=(pc,n,size,taken,samples,slow=0)=>BigInt(pc)|BigInt(n)<<12n|BigInt(size)<<26n|
    BigInt(slow)<<34n|BigInt(taken)<<35n|BigInt(samples)<<49n;
  function promote(measured) {
    const jobs=[];
    const registry=createPulmuPageRegistry({compile:req=>jobs.push(req),notify:(c,m)=>c.receive(structuredClone(m))});
    const client=createPulmuPageClient(registry.index,m=>registry.handle(client,structuredClone(m)));
    const channel=client.observe(new Uint8Array(4096),true,2n,()=>{},2);
    const first=artifact([0x3000,0x2008,0x2010,0x3018,0x2020]);
    channel.publish({tier:1,module:first,starts:[0,8,16,24,32],
      weights:BigUint64Array.of(row(0,32,3,30,32,1),row(8,128,2,24,32))});
    channel.publish({tier:1,module:artifact([0x2028]),starts:[40]});
    channel.feedback({pc:16,reason:"split"});
    channel.promote(0,Uint32Array.of(0,8,16,24,32,40),undefined,undefined,measured);
    assert.equal(jobs.length,1);
    assert.deepEqual(jobs[0].entries,[0]);
    return jobs[0];
  }
  const cold=promote(undefined);
  const valid=promote(BigUint64Array.of(row(0,16300,3,81,16300),row(8,16383,2,0,0),
    row(16,40,2,30,40),row(24,60,3,58,60),row(32,50,1,0,0),row(40,50,2,1,50)));
  assert.equal(valid.key,cold.key);
  assert.deepEqual(valid.weights,BigUint64Array.of(row(0,16332,3,81,16300,1),row(8,16383,2,24,32),row(24,60,3,58,60)));
  for (const malformed of [new Uint32Array(4),new BigUint64Array(129),
    BigUint64Array.of(row(0,30,3,32,30),row(8,10,2,9,9),row(24,30,3,4,30,1))])
    assert.deepEqual(promote(malformed).weights,cold.weights);
});

test("only a definitive unsupported result suppresses the same page promotion",()=>{
  const jobs=[];
  const registry=createPulmuPageRegistry({compile:(message,finish)=>jobs.push({message,finish})});
  const client=createPulmuPageClient(registry.index,m=>registry.handle(client,structuredClone(m)));
  const a=client.observe(new Uint8Array(4096),true,2n,()=>{},2);
  const b=client.observe(new Uint8Array(4096),true,2n,()=>{},2);
  a.promote(8);
  jobs[0].finish({error:"unavailable"});
  a.promote(8);
  b.promote(8);
  jobs[1].finish({unsupported:true});
  b.promote(8);
  assert.equal(jobs.length,2);
  b.promote(8,Uint32Array.of(0,8));
  assert.equal(jobs.length,3);
  jobs[2].finish({unsupported:true});
  const bytes=new Uint8Array(4096);
  bytes[4095]=1;
  client.observe(bytes,true,2n,()=>{},2).promote(8,Uint32Array.of(0,8));
  assert.equal(jobs.length,4);
});

test("loop resumes add only a distinct PC already published by the same baseline", () => {
  for(const header of [0,16,32,48,4096,-1,1.5,NaN,undefined]) {
    const jobs=[];
    const registry=createPulmuPageRegistry({compile:job=>jobs.push(job)});
    const client=createPulmuPageClient(registry.index,m=>registry.handle(client,structuredClone(m)));
    const channel=client.observe(new Uint8Array(4096),true,2n,()=>{},2);
    channel.publish({module,starts:[0,16],tier:1});
    channel.publish({module,starts:[32],tier:1});
    channel.promote(16,Uint32Array.of(0,16,32),undefined,header);
    assert.equal(jobs.length,1);
    assert.deepEqual(jobs[0].entries,header===0?[0,16]:[16]);
  }
});

test("baseline messages reuse subscriptions across pages without transferring live bytes", () => {
  const registry=createPulmuPageRegistry(), sent=[], compiled=[], replies=[];
  const broker=createPulmuBaselineBroker((job,finish)=>{
    compiled.push(job);
    finish({module,starts:job.entries});
  });
  const worker={jitNotifications:new Int32Array(new SharedArrayBuffer(4)),
    postMessage:data=>data.kind==="pulmuBaseline" ? client.receive(data) : pages.receive(data)};
  let fail=false;
  const send=(data,transfer=[])=>{
    if (fail) throw Error("port closed");
    const msg=structuredClone(data,{transfer});
    sent.push(msg);
    if (msg.kind==="pulmuPage") registry.handle(worker,msg);
    else broker.handle(worker,msg,registry);
  };
  const client=createPulmuBaselineClient(send,true);
  const pages=createPulmuPageClient(registry.index,send,false);
  const code=new Uint8Array(4110), leaf=new Uint8Array(4096);
  code[4109]=12;
  leaf[4095]=99;
  const observe=bytes=>pages.observe(bytes,true,2n,()=>{},2);
  const first=observe(code), second=observe(leaf);
  const options={longMode:true,maximum:2n,shared:2};
  const page=(extra={})=>client({...options,entries:[0],installed:[],hints:new Uint32Array([0]),
    channels:[first],...extra},result=>replies.push(result));
  fail=true;
  assert.throws(()=>page(),/port closed/);
  assert(!client.pending());
  fail=false;
  const initial=page();
  assert.equal(initial.referenceBytes,0);
  assert.equal(sent.length,1);
  assert.deepEqual(sent[0].sources[0].source.bytes,code);
  assert.equal(sent[0].bytes,undefined);
  assert.equal(compiled[0].bytes.at(-1),12);
  const duplicate=page();
  assert.equal(duplicate.referenceBytes,4110);
  assert.deepEqual(sent[1].sources,[{id:sent[0].sources[0].id}]);
  const region={...options,tier:"tier1",channels:[first,second],entries:[0n,4200n],edges:[],
    windows:[{delta:0n,length:4110},{delta:4096n,length:4096}]};
  const run=(extra={})=>client({...region,...extra},result=>replies.push(result));
  const pair=run();
  assert.equal(pair.sourceBytes,8206);
  assert.equal(pair.referenceBytes,4110);
  assert.equal(compiled.at(-1).bytes[4109],12);
  assert.equal(compiled.at(-1).bytes[8205],99);
  const plain=compiled.at(-1).key;
  assert.equal(run({advice:true}).referenceBytes,8206);
  assert.equal(compiled.at(-1).advice,true);
  assert.notEqual(compiled.at(-1).key,plain);
  assert.equal(run({tier:"tier2"}).referenceBytes,8206);
  assert.equal(compiled.at(-1).tier,"tier2");
  const upgrade=compiled.at(-1).key;
  const advice=Uint32Array.of(2<<12|1), weights=BigUint64Array.of(2n<<26n|42n<<12n|1n);
  assert.equal(run({tier:"tier2",advice,weights}).referenceBytes,8206);
  assert.equal(compiled.at(-1).key,upgrade);
  assert.deepEqual(compiled.at(-1).advice,advice);
  assert.deepEqual(compiled.at(-1).weights,weights);
  assert.equal(code.length,4110);
  assert.equal(leaf.length,4096);
  const valid=compiled.length;
  for (const other of [{longMode:false},{maximum:1n},{shared:true},{windows:[...region.windows.slice(0,1)]}]) {
    run(other);
    assert.equal(replies.at(-1).module,undefined);
  }
  const reference=sent[0].sources[0].id;
  assert.equal(registry.source({},reference,options),undefined);
  first.close();
  assert.equal(registry.source(worker,reference,options),undefined);
  assert.equal(compiled.length,valid);
  const changed=code.slice();
  changed[4109]=25;
  page({channels:[observe(changed)]});
  assert.equal(compiled.at(-1).bytes[4109],25);
  assert.notEqual(sent.at(-1).sources[0].id,reference);
  registry.close(worker);
  run();
  assert.equal(replies.at(-1).module,undefined);
  assert(!client.pending());
});

test("baseline subscribers share covering roots and recheck the complete window and ABI", () => {
  const {compiler,sent,reply}=workerPool(1);
  const broker=createPulmuBaselineBroker(compiler);
  const notices=[], bytes=new Uint8Array(4110);
  function request(id,entries,opts={}) {
    const worker={jitNotifications:new Int32Array(new SharedArrayBuffer(4)),
      postMessage:data=>notices.push(data)};
    broker.handle(worker,{id,bytes,entries,installed:[],hints:Uint32Array.from(entries),
      longMode:true,shared:2,maximum:2n,...opts});
    return worker;
  }
  let index=0;
  function finish(starts) {
    assert.equal(sent.length,index+1);
    reply(index++,{starts,wasmBytes:500,compileMs:3,elapsed:3});
  }
  request(1,[0,4]);
  request(2,[4],{installed:[8],hints:Uint32Array.of(4,0x1000004)});
  broker.close(request(3,[0]));
  finish([0,4,12]);
  assert.equal(sent.length,1);
  assert.deepEqual(notices.map(n=>[n.id,n.elapsed,n.compileMs,n.cache]),[[1,3,3,undefined],[2,0,3,"joined"]]);
  request(4,[12,0]);
  assert.equal(notices.at(-1).cache,"memory");
  assert.equal(notices.at(-1).compileMs,3);
  const changed=bytes.slice();
  changed[4109]=1;
  for (const opts of [{bytes:changed},{bytes:bytes.subarray(0,4096)},{longMode:false},{maximum:3n},{shared:true}]) {
    request(5,[0],opts);
    finish([0]);
    assert.equal(notices.at(-1).cache,undefined);
  }
  request(6,[20,24]);
  request(7,[24]);
  finish([20]);
  assert.deepEqual(sent[index].msg.entries,[24],"uncovered root must get its own job");
  assert.equal(notices.at(-1).id,6);
  finish([24]);
  assert.equal(notices.at(-1).id,7);
  request(8,[28,32]);
  const subscriber=request(9,[32]);
  finish([28]);
  broker.handle(subscriber,{id:9,cancel:true});
  finish([32]);
  assert.equal(notices.at(-1).id,8);
});

test("the baseline cache bounds retained source and code and refreshes a reused module", () => {
  let built=0;
  const broker=createPulmuBaselineBroker(({entries},finish)=>{
    ++built;
    finish({module,starts:entries,wasmBytes:3*1024*1024,elapsed:1,compileMs:1});
  });
  const worker={jitNotifications:new Int32Array(new SharedArrayBuffer(4)),postMessage(){}};
  for (const id of [1,2,1,3,1,2]) {
    const bytes=new Uint8Array(4096);
    bytes[0]=id;
    broker.handle(worker,{id,bytes,entries:[0],installed:[],hints:Uint32Array.of(0),
      longMode:true,shared:2,maximum:2n});
  }
  assert.equal(built,4);
});

test("the compiler delivers code before storage settles, then acknowledges only that write", async () => {
  const gate=Promise.withResolvers(),messages=[];
  const worker={
    pulmuBuild:"test",createPulmuPageCache:()=>({}),resolvePulmuInput:()=>({}),
    createPulmuOptimizer:()=>()=>({module,starts:[0],wasm:new Uint8Array([1,2,3])}),
    restorePulmuPage:async()=>undefined,storePulmuPage:()=>gate.promise,
    postMessage:result=>messages.push(result),
  };
  runInNewContext(readFileSync(new URL("../../pulmu/runtime/js/compiler-worker.js",import.meta.url),"utf8"),worker);
  await worker.onmessage({data:{kind:"pulmuInit"}});
  await worker.onmessage({data:{id:11,disk:["fixture"]}});
  await worker.onmessage({data:{id:12}});
  assert.equal(messages.length,2);
  assert.equal(messages[0].module,module);
  assert.equal(messages[0].wasm,undefined);
  assert.equal(messages[0].cachePending,true);
  assert.equal(messages[1].cachePending,undefined);
  gate.resolve();
  await new Promise(resolve=>setImmediate(resolve));
  assert.equal(messages.length,3);
  assert.deepEqual({...messages[2]},{kind:"pulmuCacheSettled",id:11});
});

test("profile shutdown includes an earlier batch and newly dirty pages",async()=>{
  const history=createPulmuHistory("v1"),writes=[];
  const cache={learn(rows){
    const batch=Promise.withResolvers();
    writes.push({rows,...batch});
    return batch.promise;
  }};
  const page=rva=>({key:"test",disk:{cache,scope:"app",rva}});
  const first=page(4096),other=page(8192);
  const record=(p,work)=>history.record(p,{tier:1,root:8,starts:[8],work});
  record(first,1024);
  record(first,2048);
  const prior=history.flush();
  assert.equal(writes.length,1);
  assert.equal(writes[0].rows.length,1);
  assert.equal(writes[0].rows[0][1].roots[0].work,2048);
  record(first,4096);
  record(other,8192);
  assert.equal(writes[0].rows[0][1].roots[0].work,2048,"the in-flight batch is a snapshot");
  const {compiler}=workerPool();
  let drained=false;
  const done=compiler.flush({profiles:history.flush()}).then(()=>{drained=true;});
  assert.deepEqual(writes[1].rows.map(([key])=>key),[["app",4096,"test"],["app",8192,"test"]]);
  writes[1].resolve();
  await new Promise(resolve=>setImmediate(resolve));
  assert(!drained);
  writes[0].reject(Error("quota"));
  await Promise.all([prior,done]);
  assert(drained);
  assert.equal(history.flush(),undefined);
  cache.learn=()=>{throw Error("storage disabled");};
  record(first,16384);
  await history.flush();
  assert.equal(history.flush(),undefined);
});

test("profiles and delivered code share one shutdown deadline",async()=>{
  const {compiler,sent,compile,reply}=workerPool();
  compile(0);
  reply(0,{cachePending:true});
  const gate=Promise.withResolvers();
  let drained=false;
  const done=compiler.flush({profiles:gate.promise}).then(()=>{drained=true;});
  await compiler.flush({profiles:gate.promise,timeout:0});
  sent[0].worker.onmessage({data:{kind:"pulmuCacheSettled",id:sent[0].msg.id}});
  await new Promise(resolve=>setImmediate(resolve));
  assert(!drained);
  gate.resolve();
  await done;
  assert(drained);
});

test("cache writes do not hold a compiler slot but survive until shutdown", async () => {
  const {compiler,sent,compile,reply,results}=workerPool(1);
  assert.equal(compiler.flush(),undefined);
  for (let i=0;i<2;i++) {
    compile(i,{key:"save/"+i});
    reply(i,{cachePending:true});
    assert.equal(results.length,i+1);
    assert.equal(results[i].cachePending,undefined);
  }
  // A late or duplicate acknowledgement cannot fulfill the next write.
  const ack=i=>sent[i].worker.onmessage({data:{kind:"pulmuCacheSettled",id:sent[i].msg.id}});
  let drained=false;
  const done=compiler.flush().then(()=>{drained=true;});
  ack(1);
  ack(1);
  await new Promise(resolve=>setImmediate(resolve));
  assert(!drained);
  ack(0);
  await done;
  assert(drained);
  assert.equal(compiler.flush(),undefined);
  assert.equal(results.length,2);
});

test("an unavailable disk cache cannot hang the last process", async () => {
  const {compiler,sent,compile,reply}=workerPool();
  compile(0);
  reply(0,{cachePending:true});
  const settled=compiler.flush();
  await compiler.flush({timeout:0});
  assert(settled instanceof Promise);
  sent[0].worker.onerror({preventDefault(){},message:"lost write"});
  await settled;
  assert.equal(compiler.flush(),undefined);
});

test("warming a compiler starts just the reusable first worker without submitting a job", () => {
  const {compiler,workers,sent,compile,reply,results}=workerPool();
  assert.equal(workers.length,0);
  compiler.prepare();
  compiler.prepare();
  assert.equal(workers.length,1);
  assert.equal(sent.length,0);
  compile(1,{reason:"hot"});
  assert.equal(sent[0].worker,workers[0]);
  reply(0);
  assert.equal(results[0].module,module);
});

test("measuring worker startup leaves dispatch immediate and does not create a spare", () => {
  const {workers,sent,compile,reply,results}=workerPool(8,undefined,undefined,3,false,true);
  const page={kind:"pulmuPageCompile",tier:"tier1",offset:0};
  compile(1,page);
  compile(2,page);
  assert.equal(sent.length,2);
  for (let i=0;i<2;i++) {
    workers[i].onmessage({data:{kind:"pulmuCompilerReady"}});
    reply(i);
    assert.equal(results[i].metrics.coldJobs,1);
    assert.ok(results[i].metrics.startupMs>=0);
  }
  for (let i=2;i<8;i++) {
    compile(i+1,page);
    reply(i);
    assert.equal(results[i].metrics.coldJobs,undefined);
  }
  assert.equal(workers.length,2);
});

test("a busy baseline can reclaim work while an additional compiler is starting", t => {
  // This case needs the hot request to arrive before startup work
  // ages past it, even when the test process is descheduled.
  t.mock.method(performance,"now",()=>0);
  const target={},collect=collectPulmu(target);
  const {compiler,workers,sent,compile,reply,results}=workerPool(8,undefined,collect,2,true);
  const ready=i=>workers[i].onmessage({data:{kind:"pulmuCompilerReady"}});
  const complete=i=>reply(i,{metrics:{timings:{},wasmBytes:100,browserMs:0.25}});
  const page={kind:"pulmuPageCompile",tier:"tier1",offset:0};
  compiler.prepare();
  compile(1,page);
  compile(2,page);
  compile(3,page).cancel();
  compile(4,{...page,reason:"hot"});
  assert.equal(workers.length,2);
  assert.equal(sent.length,1);
  ready(0);
  complete(0);
  assert.equal(sent[1].worker,workers[0]);
  assert.equal(sent[1].msg.rva,4);
  ready(1);
  ready(1);
  assert.equal(sent.length,3);
  assert.equal(sent[2].msg.rva,2);
  assert.equal(sent[2].worker,workers[1]);
  complete(2);
  complete(1);
  assert.equal(results.length,3);
  assert.equal(results[0].metrics.coldJobs,1);
  const {compilation:c}=target.pulmuStats();
  assert.equal(c.jobs,3);
  assert.equal(c.workerStarts,2);
  assert.equal(c.coldJobs,1);
  assert.ok(c.startupMs>=0);
});

test("an unacknowledged standby cannot block the last available compiler", t => {
  t.mock.method(console,"warn",()=>{});
  for (const failed of [0,1]) {
    const {workers,sent,compile,reply,results}=workerPool(8,undefined,undefined,2,true);
    const page={kind:"pulmuPageCompile",tier:"tier1",offset:0};
    compile(1,page);
    compile(2,page);
    workers[failed].onerror({preventDefault(){}});
    workers[failed].onmessage({data:{kind:"pulmuCompilerReady"}});
    assert.ok(workers[failed].stopped);
    if (failed===1) reply(0);
    assert.equal(sent.length,2);
    assert.equal(sent[1].worker,workers[1-failed]);
    reply(1);
    assert.equal(results.length,2);
    assert.equal(results[1].module,module);
  }
});

test("busy compilers keep their warm window with immediate job submission", t => {
  t.mock.timers.enable({apis:["setTimeout"]});
  for (const report of [false,true]) for (const uses of [1,8]) {
    const {workers,compile,reply}=workerPool(6,()=>0,undefined,2,false,report);
    for (let i=0;i<uses;i++) {
      compile(2*i);
      compile(2*i+1);
      if (!i && report) for (const worker of workers) worker.onmessage({data:{kind:"pulmuCompilerReady"}});
      reply(2*i+1);
      reply(2*i);
    }
    assert.equal(workers.length,2);
    t.mock.timers.tick(5001);
    assert.equal(!!workers[1].stopped,uses<8);
    t.mock.timers.tick(15000);
    assert(workers[1].stopped);
    assert(!workers[0].stopped);
  }
});

test("a standby compiler follows actual demand, core availability and idle lifetime", t => {
  t.mock.timers.enable({apis:["setTimeout"]});
  for(const [cores,load,limit,spare] of [[8,0,1,false],[2,0,2,false],[4,2,2,false],[4,0,2,true]]) {
    const {workers,sent,compile,reply}=workerPool(cores,()=>load,undefined,limit,true);
    const request=i=>compile(i,{kind:"pulmuPageCompile",tier:"tier1",offset:0});
    const ready=i=>workers[i].onmessage({data:{kind:"pulmuCompilerReady"}});
    for(let i=0;i<4;i++) {
      request(i);
      if (!i) ready(0);
      reply(i);
      assert.equal(workers.length,spare&&i===3?2:1);
    }
    if (spare) {
      ready(1);
      for(let i=4;i<20;i+=2) {
        request(i);
        request(i+1);
        assert.equal(sent[i+1].worker,workers[1]);
        reply(i+1);
        reply(i);
      }
      t.mock.timers.tick(5001);
      assert.ok(!workers[1].stopped);
      request(21);
      request(22);
      assert.equal(sent[21].worker,workers[1]);
      t.mock.timers.tick(20001);
      assert.ok(!workers[1].stopped);
      reply(20);
      reply(21);
      t.mock.timers.tick(20001);
      assert.ok(workers[1].stopped);
    }
    assert.ok(!workers[0].stopped);
  }
});

test("an unused standby expires even if its initialization acknowledgment is lost", t => {
  t.mock.timers.enable({apis:["setTimeout"]});
  const {workers,sent,compile,reply}=workerPool(8,undefined,undefined,2,true);
  for(let i=0;i<4;i++) {
    compile(i,{kind:"pulmuPageCompile"});
    reply(i);
  }
  assert.equal(workers.length,2);
  t.mock.timers.tick(5001);
  assert.ok(workers[1].stopped);
  workers[1].onmessage({data:{kind:"pulmuCompilerReady"}});
  compile(10,{kind:"pulmuPageCompile"});
  assert.equal(sent[4].worker,workers[0]);
  reply(4);
});

test("a measured page job charges the shared pool once and counts every subscriber", () => {
  const target={}, collect=collectPulmu(target);
  const {compile,reply,results}=workerPool(2,undefined,collect);
  const page={kind:"pulmuPageCompile",tier:"tier2",reason:"promote",offset:0};
  compile(1,page);
  compile(1,page);
  reply(0,{elapsed:0.5,metrics:{browserMs:0.1,wasmBytes:400,timings:{emit:0.2},nodes:20,checks:3,groups:2}});
  const {compilation,pool}=target.pulmuStats();
  assert.equal(pool.built,1);
  assert.equal(pool.restored,0);
  assert.equal(results.length,2);
  assert.equal(pool.jobs,1);
  assert.equal(pool.promotions,1);
  assert.equal(compilation.jobs,1);
  assert.equal(compilation.subscribers,2);
  assert.equal(compilation.sourceBytes,5);
  assert.equal(compilation.wasmBytes,400);
  assert.equal(compilation.timings.emit,0.2);
  assert.equal(compilation.checks,3);
  assert.equal(compilation.groups,2);
  assert(compilation.dispatchMs>=0);
  assert.equal(compilation.peak,1);
});

test("account for compiler time once, including rejected promotions and cancelled requests", () => {
  const target = {}, collect = collectPulmu(target);
  const {compile,reply} = workerPool(1,undefined,collect);
  compile(1,{});
  compile(1,{});
  compile(2,{}).cancel();
  reply(0,{elapsed:1});
  compile(3,{tier:"tier2",reason:"promote"});
  reply(1,{elapsed:2,module:undefined,unchanged:true});
  compile(4,{tier:"tier2",reason:"promote"}).cancel();
  reply(2,{elapsed:3});
  compile(5,{});
  reply(3,{elapsed:25,cache:"disk",metrics:{browserMs:4}});
  compile(6,{});
  reply(4,{elapsed:5,module:undefined,unsupported:true});
  assert.deepEqual(target.pulmuStats().pool,{
    jobs:6,elapsed:15,built:1,restored:1,unsupported:1,failed:0,unchanged:1,cancelled:1,abandoned:1,
    discardedMs:10,promotions:2,promotionMs:5,expectedCostMs:0,expectedSavingsMs:0,
  });
});

test("distinct region layouts have independent jobs even with the same source", () => {
  const {compiler,sent,reply}=workerPool(1);
  const replies=[];
  const broker=createPulmuBaselineBroker(compiler,(_,value)=>replies.push(value));
  const worker={},bytes=new Uint8Array(8192);
  for (const [id,delta] of [4096n,8192n,4096n].entries()) {
    broker.handle(worker,{id,bytes,tier:"tier2",longMode:true,shared:2,maximum:2n,entries:[0],
      windows:[{delta:0n,length:4096},{delta,length:4096}],edges:[0,1]});
  }
  reply(0);
  assert.equal(sent.length,2);
  assert.equal(replies[1].cache,"joined");
  assert.equal(replies[1].id,2);
  reply(1);
  assert.equal(replies[2].id,1);
  assert.notEqual(sent[0].msg.key,sent[1].msg.key);
});

test("private return feedback cannot reuse a plain or branch-only Tier 1 body", () => {
  const jobs=[], replies=[];
  const broker=createPulmuBaselineBroker((job,finish)=>{
    jobs.push(job);
    finish({module,starts:job.entries,wasmBytes:256,elapsed:1,compileMs:1});
  },(_worker,reply)=>replies.push(reply));
  const worker={},bytes=new Uint8Array(4096);
  const input={bytes,tier:"tier1",longMode:true,shared:2,maximum:2n,
    entries:[0],installed:[],hints:Uint32Array.of(0)};
  for (const [id,advice] of [false,true,"returns","returns",true,false].entries())
    broker.handle(worker,{id,...input,advice});
  assert.deepEqual(jobs.map(job=>job.advice),[false,true,"returns"]);
  assert.equal(new Set(jobs.map(job=>job.key)).size,3);
  assert.equal(new Set(jobs.map(job=>job.coverage)).size,3);
  assert.deepEqual(replies.slice(3).map(reply=>reply.cache),["memory","memory","memory"]);

  // Two paths can have identical counts and opposite return destinations.
  const path={...input,tier:"tier2",entries:[0n,8n,16n],hotPath:true,
    windows:[{delta:0n,length:4096}],advice:Uint32Array.of(4096,4097,4098),
    weights:BigUint64Array.of(8n,8n,8n)};
  for (const [id,to] of [8n,16n].entries())
    broker.handle(worker,{id,...path,edges:[0n,to]});
  assert.equal(jobs.length,5);
  assert.notEqual(jobs[3].key,jobs[4].key);
  // Even the same PCs and transfer counts can have a different
  // safe stopping point when the last label is a borrowed entry.
  broker.handle(worker,{id:2,...path,edges:[0n,16n],pairCount:2});
  assert.equal(jobs.length,6);
  assert.notEqual(jobs[4].key,jobs[5].key);
});

test("automatic budgets share Tier 1 observations and keep incompatible worker jobs separate",()=>{
  const make=mode=>createPulmuPageClient(new Int32Array(new SharedArrayBuffer(8192)),()=>{},mode);
  const auto=make("auto");
  assert(auto.hotPaths && auto.callLoops && auto.autoPasses);
  assert.equal(auto.promotions,false);
  assert.equal(make("paths").autoPasses,false);
  assert.equal(make(true).hotPaths,false);
  assert.equal(pulmuPassRequest({visits:1,hotPath:true,longMode:false}),undefined);
  const plan=pulmuPassRequest({visits:2048,hotPath:true,longMode:false});
  assert.equal(plan.budget,"extended");
  const messages=[],replies=[];
  const broker=createPulmuBaselineBroker((job,finish)=>{
    messages.push(job);
    finish({});
  },(_,reply)=>replies.push(reply.id));
  const input={tier:"tier2",hotPath:true,bytes:new Uint8Array(4096),longMode:false,maximum:4n,
    shared:2,atomicEpoch:true,entries:[0n,16n],windows:[{delta:0n,length:4096}],edges:[],
    weights:BigUint64Array.of(1n,2n),advice:Uint32Array.of(0,1)};
  const worker={};
  const passPlan=plan;
  for(const [id,changes] of [{},{passPlan},{passPlan:{...plan,budget:"bounded"}},
    {passPlan:{...plan,budget:"path"}},{passPlan:{...plan,reason:"another-observation"}},
    {passPlan,countPasses:true},
    {passPlan,tier:"tier1"},{passPlan,shared:1},{passPlan,atomicEpoch:false},
    {passPlan,fpFunctions:"feasible"},{passPlan,longMode:true},{passPlan,windows:undefined},
    {passPlan:{...plan,version:2}},{passPlan:{...plan,budget:"unknown"}}].entries())
    broker.handle(worker,{...input,id,...changes});
  assert.equal(replies.length,14);
  assert.equal(messages.length,6);
  assert.equal(new Set(messages.map(x=>x.key)).size,5);
  assert.equal(messages[1].key,messages[4].key);
  assert.notEqual(messages[1].key,messages[5].key);
});

test("PE32 function jobs stay distinct from ordinary traces and counter probes",()=>{
  const compiled=[],received=[];
  const broker=createPulmuBaselineBroker((job,done)=>{
    compiled.push(job);
    done({});
  },(_,msg)=>received.push(msg.id));
  const worker={};
  const request={tier:"tier2",hotPath:true,bytes:new Uint8Array(4096),longMode:false,maximum:4n,
    shared:2,entries:[0n,16n],windows:[{delta:0n,length:4096}],edges:[],
    weights:BigUint64Array.of(1n,2n),advice:Uint32Array.of(0,1)};
  // Encode both requests for every manual cycle, including passes
  // available to a weighted path without a preselected call loop.
  assert.deepEqual(pulmuCyclePasses.slice(0,21),[
    "spine","fork","checked","deferred","deep","complete","reuse","offset",
    "translations","resident","comparisons","stamps","pinned","publish","fields",
    "regions","writes","feasible","restore","ranges","continuation",
  ]);
  const cycles=pulmuCyclePasses.flatMap(name=>[name,"count-"+name]);
  const tags=cycles.map(name=>pulmuFunctionBits(name,true,true));
  assert(tags.every(t=>t>0 && t<=255));
  assert.equal(new Set(tags).size,cycles.length);
  const weighted=new Set(pulmuCyclePasses.slice(pulmuCyclePasses.indexOf("regions")));
  const variants=[{},{fpFunctions:true},{fpFunctions:"count"},{fpFunctions:"loop"},{fpFunctions:"count-loop"},
    {fpFunctions:"local"},{fpFunctions:"count-local"},{fpFunctions:"retry"},{fpFunctions:"count-retry"},
    ...pulmuCyclePasses.flatMap(name=>{
      const callLoop=!weighted.has(name);
      return [
        {fpFunctions:name,callLoop,hotPath:!callLoop},
        {fpFunctions:"count-"+name,callLoop},
        {fpFunctions:name,hotPath:callLoop},
        {fpFunctions:"count-"+name,callLoop:true,longMode:true},
      ];
    }),
    {fpFunctions:"count-count"},{fpFunctions:"count-"},{fpFunctions:"count-spine",callLoop:true,tier:"tier1"},
    {fpFunctions:"spine"},{fpFunctions:"count-spine",callLoop:true,longMode:true},
    {fpFunctions:"count-retry",callLoop:true,hotPath:false},
    {fpFunctions:"loop",hotPath:false},{fpFunctions:"retry",hotPath:false},{fpFunctions:true,longMode:true},
    {fpFunctions:true,tier:"tier1"},{fpFunctions:true,hotPath:false},{fpFunctions:"unknown"}];
  variants.forEach((change,id)=>broker.handle(worker,{...request,id,...change}));
  assert.deepEqual(received,variants.map((_,i)=>i));
  assert.deepEqual(compiled.map(job=>job.fpFunctions),[undefined,true,"count","loop","count-loop",
    "local","count-local","retry","count-retry",...cycles]);
  assert.equal(new Set(compiled.map(job=>job.key)).size,compiled.length);
  broker.close(worker);
});

test("single-loop proofs cannot reuse a normal region or a different set of votes",()=>{
  const jobs=[],replies=[],worker={};
  const broker=createPulmuBaselineBroker((job,finish)=>{
    jobs.push(job);
    finish({module,starts:job.entries,wasmBytes:256,elapsed:1,compileMs:1});
  },(_,reply)=>replies.push(reply));
  const input={bytes:new Uint8Array(4096),tier:"tier2",longMode:true,shared:2,maximum:2n,
    entries:[128n],windows:[{delta:0n,length:4096}],edges:[],advice:Uint32Array.of(0x3030b000),
    weights:BigUint64Array.of(12n<<12n)};
  for(const [id,extra] of [{},{loopBody:true},{loopBody:true,weights:BigUint64Array.of(8n<<12n)},
      {loopBody:true,weights:undefined},{loopBody:true,hotPath:true},{loopBody:true,entries:[0n,128n]}].entries())
    broker.handle(worker,{id,...input,...extra});
  assert.equal(jobs.length,3);
  assert.equal(new Set(jobs.map(job=>job.key)).size,3);
  assert.deepEqual(replies.map(r=>!!r.module),[true,true,true,false,false,false]);
});

test("opposite branch profiles must not share a single-entry compilation", () => {
  const {compiler,sent,reply}=workerPool(1);
  const replies=[];
  const broker=createPulmuBaselineBroker(compiler,(_,value)=>replies.push(value));
  const worker={},bytes=new Uint8Array(4096);
  const input={bytes,tier:"tier2",longMode:true,shared:2,maximum:2n,entries:[0n,8n],
    windows:[{delta:0n,length:4096}],edges:[],hotPath:true,advice:new Uint32Array([8192,4097])};
  for (const [id,weight] of [8n,16n,8n].entries()) {
    broker.handle(worker,{id,...input,weights:new BigUint64Array([weight,1n])});
  }
  reply(0);
  assert.equal(sent.length,2);
  assert.equal(replies[1].id,2);
  assert.equal(replies[1].cache,"joined");
  assert.notEqual(sent[0].msg.key,sent[1].msg.key);
  reply(1);
  broker.handle(worker,{id:3,...input});
  assert.equal(replies.at(-1).id,3);
  assert.equal(replies.at(-1).module,undefined);
  assert.equal(sent.length,2);
});

test("loop requests share sampled edges but never coalesce with a full region", () => {
  const {compiler,sent,reply}=workerPool(1);
  const broker=createPulmuBaselineBroker(compiler,()=>{});
  const worker={},bytes=new Uint8Array(8192);
  const client=createPulmuPageClient(new Int32Array(new SharedArrayBuffer(8192)),()=>{},"loop");
  const page=client.observe(bytes.subarray(0,4096),false,2n,()=>{},2,0n);
  assert.equal(client.callLoops,true);
  assert.equal(client.promotions,false);
  assert.equal(page.promote,undefined);
  assert.equal(page.feedback,undefined);
  for (const [id,callLoop] of [false,true,true].entries()) {
    broker.handle(worker,{id,bytes,tier:"tier2",longMode:false,shared:2,maximum:2n,entries:[5n,4096n],
      windows:[{delta:0n,length:4096},{delta:4096n,length:4096}],edges:[],callLoop});
  }
  reply(0);
  assert.equal(sent.length,2);
  assert.notEqual(sent[0].msg.key,sent[1].msg.key);
  assert.equal(sent[1].msg.callLoop,true);
  reply(1);
  assert.equal(sent.length,2);
});

test("a shared job uses one arena, exact snapshots and independent subscribers", () => {
  const {compile,reply,workers,sent,results} = workerPool();
  const first = compile(123, {pc:0x1000n});
  compile(123, {pc:0x2000n});
  compile(123, {reason:"hot"});
  first.cancel();
  assert.equal(sent.length, 1);
  assert.equal(workers.length, 1);
  compile(123, {bytes:new Uint8Array([9,1,0,3,4])});
  assert.equal(workers.length, 2);
  assert.equal(sent.length, 2);
  // A reply for a different worker must not consume that worker's job.
  workers[1].onmessage({data:{id:sent[0].msg.id, module}});
  assert.equal(results.length, 0);
  reply(1);
  assert.equal(results[0].metrics.parallel, 2);
  reply(0);
  assert.equal(results.length, 3);
  assert.equal(results[2].cache, "joined");
  assert.equal(results[2].metrics, undefined);
  compile(123, {bytes:new Uint8Array([1,2,3])});
  compile(123, {tier:"tier2"});
  compile(123, {bytes:new Uint8Array([9,9,2,3,4])});
  assert.equal(sent.length,4);
  reply(2);
  assert.equal(sent.length,5);
  reply(3);
  reply(4);
  assert.equal(results.length,6);
});

test("a paid private version can precede a peer without preempting Tier 1 or changing its savings",t=>{
  let now=0;
  t.mock.method(performance,"now",()=>now);
  for (const delay of [0.5,1.5]) {
    const events=[],{compile,reply,sent}=workerPool(2,()=>0,e=>events.push(e),1);
    compile(0);
    const submit=(pc,paid)=>compile(pc,{kind:"pulmuPageCompile",tier:"tier2",reason:"promote",
      passPlan:{budget:"path"},forecast:{costMs:1,savedMs:2,paid}});
    submit(1,false);
    now+=delay;
    submit(2,true);
    compile(3,{tier:"tier1"});
    for(let i=0;i<4;++i) reply(i);
    assert.deepEqual(sent.map(r=>r.msg.rva),delay<1?[0,3,2,1]:[0,3,1,2]);
    assert.deepEqual(events.slice(-2).map(e=>e.savedMs),[2,2]);
  }
});

test("compiler queue reconsiders verified subscribers and ages past optimistic forecasts", t => {
  let now=0;
  t.mock.method(performance,"now",()=>now);
  for (const cancel of [false,true]) {
    const events=[],{compile,reply,sent}=workerPool(2,()=>0,e=>events.push(e),1);
    const submit=(pc,costMs,savedMs,reason="hot")=>compile(pc,{
      kind:"pulmuPageCompile",tier:reason==="hot"?"tier1":"tier2",reason,forecast:{costMs,savedMs},
    });
    compile(0);
    submit(1,0,Infinity); // Invalid estimates preserve queue order.
    now+=9;
    submit(2,10,2);
    submit(3,10,1);
    submit(4,1,5);
    const urgent=submit(3,0.05,5);
    if(cancel) urgent.cancel();
    submit(5,1,10000,"promote");
    for(let i=0;i<6;i++) reply(i);
    assert.deepEqual(sent.map(r=>r.msg.rva),cancel?[0,1,4,2,3,5]:[0,1,3,4,2,5]);
    assert.equal(events[1].savedMs,undefined);
    assert.equal(events[cancel?4:2].costMs,cancel?10:0.05);
    assert.equal(events[cancel?4:2].subscribers,cancel?1:2);
  }
});

test("queue priority, pending startup promotion and cancellation on a busy host", () => {
  const {compile,reply,sent,results} = workerPool(8, () => 7);
  compile(10);
  compile(11, {reason:"promote", tier:"tier2"});
  const old = compile(12);
  compile(13, {reason:"hot"});
  compile(14, {reason:"hot"}).cancel();
  const raised = compile(15);
  raised.raise();
  old.cancel();
  old.cancel();
  assert.equal(sent.length,1);
  for (let i=0; i<4; ++i) reply(i);
  assert.deepEqual(sent.map(s => s.msg.rva),[10,13,15,11]);
  assert.ok(results.every(r => r.metrics.queueMs >= 0 && r.metrics.parallel === 1));
});

test("a failed worker does not stop work on its peers", () => {
  const {compile,reply,workers,sent,results} = workerPool();
  compile(1);
  compile(2);
  compile(3);
  const warn = console.warn;
  try {
    console.warn = () => {};
    workers[1].onerror({message:"test", preventDefault() {}});
  } finally { console.warn = warn; }
  assert.equal(workers[1].stopped, true);
  assert.equal(results[0].module, undefined);
  reply(0);
  assert.equal(sent[2].worker, workers[0]);
  reply(2);
  assert.equal(results.length,3);
  assert.equal(results[2].module,module);
});

test("guest pressure follows active ticks and handles thread churn", () => {
  const workers = new Map([1,2,3].map(i=>[i,{userTime:new BigUint64Array(new SharedArrayBuffer(16))}]));
  const load = pulmuGuestLoad(() => [{workers}]);
  assert.equal(load(0),0);
  for (const {userTime} of workers.values()) Atomics.store(userTime,0,320000n);
  assert.equal(load(1),0);
  assert.equal(load(32),3);
  workers.delete(1);
  Atomics.add(workers.get(2).userTime,0,160000n);
  assert.equal(load(64),0.5);
  assert.equal(load(96),0);
});

test("unmapping and process teardown cancel unneeded queued page compilations", () => {
  const {compiler,compile,reply,sent}=workerPool(1);
  compile(1);
  const w={},broker=createPulmuBaselineBroker(compiler,()=>assert.fail("unexpected notification"));
  for (const close of [false,true]) {
    broker.handle(w,{id:1,bytes:new Uint8Array(4096),entries:[0],installed:[],hints:[],
      maximum:2n,longMode:true,shared:2});
    if (close) broker.close(w);
    else broker.handle(w,{id:1,cancel:true});
  }
  reply(0);
  assert.deepEqual(sent.map(s=>s.msg.rva),[1]);
});

function executable() {
  const file = new Uint8Array(0x2100).subarray(0x100);
  const pe = new DataView(file.buffer, file.byteOffset, file.length);
  pe.setUint16(0, 0x5a4d, true);
  pe.setUint32(60, 64, true);
  pe.setUint32(64, 0x4550, true);
  pe.setUint16(68, 0x8664, true);
  pe.setUint16(70, 2, true);
  pe.setUint16(84, 112, true);
  pe.setUint16(88, 0x20b, true);
  pe.setUint32(104, image.entry, true);
  pe.setUint32(144, image.size, true);
  pe.setUint32(212, 0x1000, true);
  pe.setUint32(216, 0x1400, true);
  pe.setUint32(220, 512, true);
  pe.setUint32(236, 0x20000000, true);
  pe.setUint32(252, 0x3000, true);
  pe.setUint32(256, 0x200, true);
  pe.setUint32(260, 0x1600, true);
  file.set([0xb8, 42, 0, 0, 0, 0xc3], 512);
  return file;
}

test("profile keys reject truncated PE headers and distinguish executable section changes", () => {
  const file = executable();
  for (let i = 0; i < 280; ++i) assert.equal(pulmuImageKey(file.subarray(0,i)), null);
  const key = pulmuImageKey(file);
  assert.ok(key);
  file[512] ^= 1;
  assert.notEqual(pulmuImageKey(file), key);
});
