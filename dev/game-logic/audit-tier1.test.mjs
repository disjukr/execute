// SPDX-License-Identifier: MIT
import test from "node:test";
import assert from "node:assert/strict";
import {audit,installations,observedBlocks,promotionStage,rotations,traffic,unlinkedWork} from "./audit-tier1.mjs";

test("rotation estimates follow install time, thread and decoded step counts",()=>{
  const row=(thread,pc,installedMs,blocks)=>({thread,pc,bodyId:installedMs,
    pathTiming:{installedMs,blocks,closed:true,quote:{gainNs:50}}});
  const earlier=row("a","20",4,[["20",1],["10",2],["30",7]]);
  const later=row("a","10",5,[["10",2],["20",1]]);
  assert.deepEqual(rotations([later,{...earlier,thread:"b"},{},earlier]),[
    {thread:"a",prior:"20",pc:"10",priorBody:4,bodyId:5,total:10,omitted:7,bypassNs:35,gainNs:50}]);
});

test("rotations charge shared prefixes only with delivered pass credit",()=>{
  const row=(pc,bodyId,blocks,extra)=>({thread:"a",pc,bodyId,pathTiming:{
    installedMs:bodyId,blocks,closed:true,selection:{applied:"feasible"},
    quote:{gainNs:100,extra,expectedExtraNs:90}}});
  const first=row("1",1,[["1",1],["2",1],["3",8]],40);
  const second=row("2",2,[["2",4],["1",2],["4",2]],80);
  const cost={thread:"a",prior:"1",pc:"2",priorBody:1,bodyId:2,total:10,omitted:8,
    bypassNs:80,gainNs:100};
  assert.deepEqual(rotations([first,second]),[{...cost,common:2,overlapNs:8}]);
  second.pathTiming.quote.extra=0;
  assert.deepEqual(rotations([first,second]),[cost]);
});

const common={thread:"one",tier:"tier1",image:"program",calls:10,retired:60};
test("tail excludes the most expensive entries of both tiers before classifying",()=>{
  const rows=Array.from({length:100},(_,i)=>({...common,pc:String(i),samples:10,
    estimatedMs:i+10,tier:i%3?"tier2":"tier1"}));
  const other=[{...common,pc:"0",tier:"tier2",estimatedMs:1,samples:2},
    {...common,pc:"200",estimatedMs:3,samples:1}];
  const {after100}=audit({entries:other.concat(rows)});
  assert.equal(after100.entries,2);
  assert.equal(after100.percent,75);
  assert.equal(after100.tier1,1);
  assert.equal(after100.lengths[0].key,"<8");
  assert.equal(after100.promotions,undefined);
});

test("a shared PC preserves clock correction and separate nomination histories",()=>{
  const binding=(instance,ns,samples,edges,extra={})=>({...common,pc:"7",instance,bodyId:instance,
    calls:samples*20,retired:samples*120,timing:{ns,samples},frameInputs:4,frameOutputs:5,
    promotion:{edges,eligible:1,self:0,run:Math.min(8,edges),pairs:edges>=8?1:0,...extra}});
  const start={session:"id",capturedMs:1,promotions:[binding(2,100,1,5)]};
  const end={session:"id",capturedMs:2,promotions:[
    binding(2,105,2,8,{merged:1}),binding(5,25,1,2),binding(6,50,1,11,{run:5,pairs:0})]};
  const costs={fromMs:1,toMs:2,entries:[{...common,pc:"7",calls:60,retired:360,
    estimatedMs:50,samples:3,sampledNs:80}],totals:[{...common,clockNs:10}]};
  const parts=installations(costs,{start,end});
  assert.deepEqual(parts.map(e=>[e.stage,e.driveEdges,e.drivePairs,e.calls]),[
    ["merged",3,1,20],["fewEdges",2,0,20],["dispersed",11,0,20]]);
  assert.equal(parts[0].estimatedMs,0);
  assert.equal(parts[1].estimatedMs,15/55*50);
  const {all}=audit(costs,{start,end});
  assert.equal(all.layout.slots,540);
  assert.equal(all.shortLayouts[0].key,"<16");
  assert.equal(all.shortLayouts[0].calls,60);
  const layouts=end.promotions.map((row,i)=>({...row,frameInputs:[11,59,undefined][i]}));
  const bySize=audit(costs,{start,end:{...end,promotions:layouts}}).all.shortLayouts;
  assert.deepEqual(bySize.map(r=>[r.key,r.calls,r.ms]),[
    ["unknown",20,40/55*50],["64+",20,15/55*50],["16-31",20,0]]);
  assert.equal(all.promotions.reduce((s,r)=>s+r.ms,0),all.ms);
  assert.equal(all.barriers[0].key,"sampling");
  assert.equal(all.barriers[0].shortMs,50);
  assert.equal(all.barriers[0].multipleMs,0);
  assert.throws(()=>installations(costs,{start,end:{...end,session:"wrong"}}),/snapshots/);
  assert.throws(()=>installations(costs,{start,end:{...end,promotions:[]}}),/samples/);
  end.promotions[0].promotion.edges=4;
  assert.throws(()=>installations(costs,{start,end}),/evidence/);
});

test("shared body costs are split across barriers without counting a PC twice",()=>{
  const end={session:"id",capturedMs:2,promotions:["1","2","3"].map((pc,i)=>({
    ...common,pc,instance:i+1,bodyId:42,retired:i===1?200:60,timing:{ns:1000,samples:1},
    promotion:{eligible:1,edges:0,pairs:0,self:0,...(i===0?{}:i===1?{pathJob:1,spineWeakBranch:1}:{promoted:1})},
  }))};
  const entries=end.promotions.map(({pc,retired},i)=>({...common,pc,retired,estimatedMs:i+1,samples:1,sampledNs:1000}));
  const {all}=audit({fromMs:1,toMs:2,entries,totals:[{...common,clockNs:0}]},
    {start:{session:"id",capturedMs:1,promotions:[]},end});
  assert.equal(all.bodies.multipleMs,6);
  assert.deepEqual(all.barriers.map(r=>[r.key,r.ms,r.shortMs,r.multipleMs,r.shortMultipleMs]),[
    ["promoted",3,3,3,3],["spine",2,0,2,0],["sampling",1,1,1,1]]);
  Object.assign(end.promotions[0].promotion,{edges:12,run:8,pairs:1,suppressed:1});
  const second=audit({fromMs:1,toMs:2,entries,totals:[{...common,clockNs:0}]},
    {start:{session:"id",capturedMs:1,promotions:[]},end});
  assert.deepEqual(second.all.barriers.map(r=>[r.key,r.ms]),[
    ["promoted",3],["spine",2],["suppressed",1]]);
});

test("incoming handoffs do not imply an outgoing nomination",()=>{
  const stage=(extra,cache)=>promotionStage({promotion:{eligible:1,edges:8,self:0,...extra},cache});
  assert.equal(stage({incoming:2,edges:6}),"fewEdges");
  assert.equal(stage({reviewing:1,edges:0}),"noEdges");
  assert.equal(stage({reviewing:1,reviewed:1,edges:0}),"reviewed");
  assert.equal(stage({reviewed:1,pathJob:1,unsupported:1}),"unsupported");
  assert.equal(stage({reviewed:1,promoted:1}),"promoted");
  assert.equal(stage({incoming:2,edges:0}),"noEdges");
  assert.equal(stage({self:8}),"self");
  assert.equal(stage({passPrice:2,pairs:1,considered:2}),"passPrice");
  assert.equal(stage({pathJob:1,late:1,merged:1}),"merged");
  assert.equal(stage({eligible:0},"fallback"),"fallback");
  assert.equal(stage({callJob:1,promoted:1}),"promoted");
  assert.equal(stage({pathJob:3,spineEarlyCycle:3}),"spineEarlyCycle");
  assert.equal(stage({pathJob:3,spineEarlyCycle:2,spineLowWeight:1}),"multipleStops");
});

test("one advice record per block is weighted by interval visits across pages",()=>{
  const row={thread:"one",bodyId:2,pc:"8320",blockCounts:[[20,3,800,-1,0x343]]};
  const costs={blocks:[{thread:"one",body:2,pc:"8212",visits:10,size:3},
    {thread:"two",body:2,pc:"8212",visits:19,size:3}]};
  assert.deepEqual(observedBlocks(costs,{end:{promotions:[row]}}),{
    blocks:1,visits:10,steps:30,checks:30,writers:10,branches:0,cycles:10,mixed:{address:10}});
  assert.throws(()=>observedBlocks(costs,{end:{promotions:[row,row]}}),/Duplicate/);
  const mixed={...row,unlinkedBlocks:[["28",5,99,-1,0x115]]};
  costs.blocks.push({thread:"one",body:2,pc:"28",visits:4,size:5,taken:2});
  assert.deepEqual(observedBlocks(costs,{end:{promotions:[mixed]}}),{
    blocks:2,visits:14,steps:50,checks:50,writers:14,branches:4,cycles:10,mixed:{address:10,accepted:4}});
  mixed.unlinkedBlocks.push(["8212",3,900,-1,0]);
  assert.throws(()=>observedBlocks(costs,{end:{promotions:[mixed]}}),/Duplicate/);
});

test("unlinked blocks use interval visits once per body, even across several public PCs",()=>{
  const first={thread:"x",instance:4,pc:"4",bodyId:7,retired:"30"};
  const second={...first,instance:5,pc:"88",retired:"13"};
  const row={...first,retired:"67",unlinkedBlocks:[["8200",4,100,-1,0]]};
  const trace={start:{promotions:[first]},end:{promotions:[row,second]}};
  const block={thread:"x",body:7,pc:"8200",size:4,visits:10};
  const costs={blocks:[block,{...block,thread:"y"},{...block,body:8},{...block,pc:"4",size:1}]};
  assert.deepEqual(unlinkedWork(costs,trace),{bodies:1,visits:10,steps:40,top:[
    {thread:"x",body:7,entries:2,head:{pc:"4",retired:37},retired:50,visits:10,steps:40,localSteps:10,
      blocks:[{pc:"8200",size:4,visits:10}]}]});
  assert.equal(unlinkedWork(costs,{...trace,end:{promotions:[first]}}),undefined);
  trace.end.promotions.push(row);
  assert.throws(()=>unlinkedWork(costs,trace),/Duplicate/);
});

test("aggregate transfer counters exclude high water marks",()=>{
  const worker=(thread,n)=>({thread,transfers:{load4:n,maxTrips:65}});
  assert.deepEqual(traffic({threads:[worker(1,34)]},
    {threads:[worker(1,56),worker(2,90)]}),{load4:112});
});
