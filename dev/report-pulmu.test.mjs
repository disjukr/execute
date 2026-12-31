// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { runInNewContext } from "node:vm";
import { tmpdir } from "node:os";
import { join } from "node:path";
import test from "node:test";
import { collectPulmu } from "../lib/tests/pulmu-trace.ts";
import { comparePasses } from "./pulmu-passes.mjs";
import {captureBodyTimes,bodyTimes,readBodyTimes} from "./pulmu-body-times.mjs";

test("archived paths never become CFG samples and old timer indices are rejected",()=>{
  const entries=[{tier:"tier1"},{tier:"tier2"}];
  const table=readBodyTimes({entries,totals:entries});
  assert.deepEqual(table.entries,[{tier:"tier1"},{tier:"tier3"}]);
  assert.equal(table.totals[1].tier,"tier3");
  assert.equal(readBodyTimes(table),table);
  assert.throws(()=>readBodyTimes({...table,tierSchema:3}),/schema/);
  assert.throws(()=>captureBodyTimes({threads:[{timings:Array(21)}],entries}),/timer layout/);
  const timings=Array.from({length:31},()=>({samples:0,ns:0,calls:0}));
  timings[30]={samples:10,ns:50};
  for (const i of [1,2,3,4]) timings[i]={samples:10,ns:100*i,calls:1000};
  const snapshot=captureBodyTimes({threads:[{thread:"a",timings}],entries:[]});
  const {totals}=bodyTimes(snapshot);
  assert.deepEqual(totals.map(t=>[t.tier,+t.estimatedMs.toFixed(6)]),[["tier1",0.005],["tier2",0.015],["tier3",0.025]]);
  assert.throws(()=>bodyTimes({...snapshot,tierSchema:undefined}),/tier schema/);
});

test("Tier 2 interval graphs include unused installs and subtract prior work",()=>{
  const entry={thread:"a",instance:6,tier:"tier2",pc:"4096",bodyId:3,bodyBytes:512,
    calls:4,retired:32,misses:0,shortBudget:0,graphTiming:{requestedMs:3,installedMs:4,blocks:3,steps:7}};
  const at=(capturedMs,...entries)=>captureBodyTimes({session:"cpu",capturedMs,threads:[],entries});
  const begin=at(5,entry);
  const end=at(8,{...entry,calls:7,retired:80},{...entry,instance:7,bodyId:4,calls:0,retired:0});
  const {graphs}=bodyTimes(end,begin);
  assert.deepEqual(graphs.map(e=>[e.body,e.prior,e.calls,e.retired,e.blocks,e.steps]),
    [[3,true,3,48,3,7],[4,false,0,0,3,7]]);
  assert.throws(()=>bodyTimes(at(9,{...entry,bodyId:7}),begin),/graph identity/);
});

test("profile snapshots retain nomination evidence separately from the public PC",()=>{
  const stats={},send=collectPulmu(stats);
  send({kind:"pulmuStats",group:1,pid:2,tid:3,
    entries:[3,7].map((instance,i)=>({
      instance,pc:256n,bodyId:instance,tier:"tier1",calls:10n,retired:60n,misses:0n,
      promotion:{eligible:1,edges:9-i*8,self:0,run:i?1:8,pairs:i?0:1},
      blockCounts:[[256,6,10,-1,0x101]],
      ...(!i && {unlinkedBlocks:[["8589934848",3,8,-1,0x121]]}),
    }))});
  const {promotions,blocks}=captureBodyTimes({threads:[],entries:stats.pulmuFunctions()});
  assert.deepEqual(promotions.map(e=>[e.instance,e.pc,e.promotion.pairs,e.blockCounts[0][4]]),
    [[3,"256",1,0x101],[7,"256",0,0x101]]);
  assert.deepEqual(blocks[0],["1/2/3",3,"256",6,10,-1]);
  assert.equal(blocks.length,3);
  assert.deepEqual(blocks[1],["1/2/3",3,"8589934848",3,8,-1]);
  assert.deepEqual(promotions.flatMap(e=>e.unlinkedBlocks??[]),[["8589934848",3,8,-1,0x121]]);
});

test("direct call and checked return counters survive worker collection and binding replacement",()=>{
  function capture(ms,...rows) {
    const stats={},send=collectPulmu(stats);
    send({kind:"pulmuStats",group:1,pid:2,tid:3,
      entries:rows.map(([instance,pc,direct,resumed,bodyId=44,policy="values"])=>({
        instance,pc,bodyId,tier:"tier3",calls:20+ms,retired:19,misses:0,
        callGroup:{policy,target:"100",site:String(pc+7),size:2,visits:1024,direct,resumed},
      }))});
    return captureBodyTimes({session:"a",capturedMs:ms,threads:[],entries:stats.pulmuFunctions()});
  }
  const start=capture(1,[0,7,10,9],[1,20,2,1]);
  const end=capture(2,[0,7,12,10],[1,20,2,1],[2,7,3,3,45]);
  assert.deepEqual(bodyTimes(end,start).callGroups.map(e=>[e.body,e.pc,e.direct,e.resumed]),
    [[44,"7",2,1],[44,"20",0,0],[45,"7",3,3]]);
  assert.throws(()=>bodyTimes(capture(2,[0,7,9,9]),start),/cumulative direct/);
  assert.throws(()=>bodyTimes(capture(2,[0,7,10,10]),start),/direct returns/);
  assert.throws(()=>bodyTimes(capture(2,[0,7,12,10,45]),start),/identity/);
  assert.throws(()=>bodyTimes(capture(2,[1,7,3,2,45,"call"])),/direct returns/);
});

test("body times isolate measured entries between synchronized thread snapshots",()=>{
  function thread(id,clock,scale=1) {
    const timings=Array(31).fill(null);
    timings[1]={calls:scale*4000,samples:scale*100,ns:scale*100*(50+clock)};
    timings[2]=timings[3]={calls:0,samples:0,ns:0};
    timings[30]={samples:scale*100,ns:scale*100*clock};
    return {thread:id,timings};
  }
  function entry(thread,instance,samples,ns,pc="8192") {
    return {thread,instance,tier:"tier1",timing:{samples,ns},pc};
  }
  const start={session:"a",capturedMs:1,threads:[thread("x",10)],entries:[entry("x",0,100,6000)]};
  const end={session:"a",capturedMs:2,threads:[thread("x",10,2),thread("y",30)],
    entries:[entry("x",0,105,6670),entry("x",1,10,480),entry("y",0,10,2300),entry("x",2,3,10,"16384")]};
  const before=runInNewContext("("+captureBodyTimes+")(start)",{start});
  const after=captureBodyTimes(end);
  const {entries,totals}=bodyTimes(after,before);
  assert.equal(totals.length,2);
  assert.equal(totals[0].calls,4000);
  assert.equal(totals[0].estimatedMs,0.2);
  assert.deepEqual(entries.map(e=>[e.thread,e.samples,e.percent,e.estimatedMs]),
    [["y",10,40,0.08],["x",15,20,0.04],["x",3,0,0]]);
  assert.throws(()=>bodyTimes(before,after),/ordered/);
  assert.throws(()=>bodyTimes(after,{...before,session:"b"}),/session/);
  assert.throws(()=>bodyTimes({...after,entries:[{...after.entries[0],samples:1}]},before),/cumulative/);
  before.entries[0].pc="123";
  assert.throws(()=>bodyTimes(after,before),/identity/);
});

test("body intervals keep actual work separate from timing samples and active block visits",()=>{
  const timings=Array(31).fill({calls:10,samples:10,ns:300});
  timings[30]={samples:10,ns:50};
  const entry={thread:"x",tier:"tier1",instance:3,pc:"8200",bodyId:41,
    calls:"101",retired:"16000",shortBudget:"3",misses:"1",blockCounts:[[8,8,2000,1995],[16,3,2,-1]]};
  const run=({entries,ms})=>runInNewContext("("+captureBodyTimes+")(x)",{
    x:{session:"s",capturedMs:ms,threads:ms===2?[{thread:"x",timings}]:[],entries}});
  const start=run({entries:[entry],ms:1});
  const final={...entry,calls:"106",retired:"16320",shortBudget:"4",
    timing:{ns:300,samples:1,retired:77},blockCounts:[[8,8,2040,2034],[16,3,3,-1]]};
  const end=run({entries:[final],ms:2});
  const {entries:[cost],blocks}=bodyTimes(end,start);
  assert.deepEqual([cost.samples,cost.calls,cost.retired,cost.misses,cost.shortBudget],[1,5,320,0,1]);
  assert.deepEqual(blocks.map(b=>[b.pc,b.size,b.visits,b.taken]),[["8200",8,40,39],["8208",3,1,undefined]]);
  const prior=run({entries:[{...entry,unlinkedBlocks:[["16392",5,88,-1,0]]}],ms:1});
  const next=run({entries:[final,{...entry,instance:8,pc:"16392",blockCounts:[[8,5,90,-1,0]]}],ms:2});
  assert.deepEqual(bodyTimes(next,prior).blocks.at(-1),
    {thread:"x",body:41,pc:"16392",size:5,visits:2,taken:undefined});
  assert.throws(()=>bodyTimes(run({entries:[{...final,calls:"90"}],ms:2}),start),/cumulative calls/);
  assert.throws(()=>bodyTimes(run({entries:[{...final,blockCounts:[[8,8,2000,1996]]}],ms:2}),start),/block counts/);
  assert.throws(()=>bodyTimes(run({entries:[{...final,pc:"8192"}],ms:2}),start),/counter identity/);
});

test("body intervals count completed function trips once even without timing samples",()=>{
  const row={thread:"a",tier:"tier3",instance:1,bodyId:9,pc:"8200",functionCommits:14};
  const snap=(entries,ms=2)=>runInNewContext("("+captureBodyTimes+")(input)",{
    input:{session:"s",capturedMs:ms,threads:[],entries}});
  const start=snap([{...row,functionCommits:10}],1);
  const end=snap([row,{...row,pc:"8208",instance:2},{...row,bodyId:10,instance:3,functionCommits:1},
    {...row,thread:"b",functionCommits:0},{...row,bodyId:12,functionCommits:undefined}]);
  assert.deepEqual(bodyTimes(end,start).functions,[
    {thread:"a",body:9,pcs:["8200","8208"],commits:4},
    {thread:"a",body:10,pcs:["8200"],commits:1},
    {thread:"b",body:9,pcs:["8200"],commits:0},
  ]);
  assert.throws(()=>bodyTimes(snap([row,{...row,functionCommits:13}]),start),/Inconsistent/);
  assert.throws(()=>bodyTimes(snap([{...row,functionCommits:8}]),start),/cumulative/);
  assert.throws(()=>bodyTimes(snap([{...row,bodyId:undefined}]),start),/Invalid/);
  assert.equal(bodyTimes(snap([]),start).functions,undefined);
});

test("counted function paths retain arm identity and distinguish late aborts",()=>{
  const entry={thread:"a",tier:"tier3",instance:1,bodyId:7,pc:"4",functionCommits:10,
    functionPaths:{started:14,ready:11,arms:[[19,1],[19,7],[31,2]]}};
  const snap=(entries,ms=2)=>runInNewContext("("+captureBodyTimes+")(input)",{
    input:{session:"s",capturedMs:ms,threads:[],entries}});
  const start=snap([{...entry,functionCommits:5,
    functionPaths:{started:6,ready:5,arms:[[19,1],[19,3],[31,1]]}}],1);
  const end=snap([entry,{...entry,pc:"8",instance:2}]);
  assert.deepEqual(bodyTimes(end,start).functions,[
    {thread:"a",body:7,pcs:["4","8"],commits:5,
      paths:{started:8,ready:6,arms:[[19,0],[19,4],[31,1]],instructions:107,aborted:3,late:1}}]);
  assert.equal(bodyTimes(end).functions[0].paths.instructions,214);
  assert.equal(bodyTimes(end,end).functions[0].paths.instructions,0);
  const withCounts=x=>({...entry,functionPaths:{...entry.functionPaths,...x}});
  const early=snap([withCounts({started:13,reasons:{mapping:2,budget:0}})],1);
  const late=snap([withCounts({reasons:{budget:1,mapping:2}})]);
  assert.deepEqual(bodyTimes(late,early).functions[0].paths.reasons,{budget:1,mapping:0});
  assert.throws(()=>bodyTimes(late,start),/rejection/);
  assert.throws(()=>bodyTimes(snap([withCounts({reasons:{mapping:1}})])),/rejection/);
  assert.throws(()=>bodyTimes(snap([withCounts({reasons:{budget:2,mapping:1}})]),early),/path count/);
  assert.throws(()=>bodyTimes(snap([entry,withCounts({started:15})])),/Inconsistent/);
  for(const value of [{started:11},{ready:9},{ready:15},{arms:[[19,0],[19,8],[31,2]]},
    {arms:[[19,2],[19,7],[31,2]]},{arms:[[19,1],[20,7],[31,2]]},{arms:[[19,8],[31,2]]},
    {arms:[[19,1],[19,7],[-1,2]]},{arms:[[19,1],[19,7.5],[31,1.5]]}])
    assert.throws(()=>bodyTimes(snap([withCounts(value)]),start),/function path/);
  assert.throws(()=>bodyTimes(snap([{...entry,functionPaths:undefined}]),start),/paths changed/);
});

function fixture(t) {
  const root = mkdtempSync(join(tmpdir(),"pulmu-report-"));
  t.after(() => rmSync(root,{recursive:true,force:true}));
  mkdirSync(join(root,"tests"));
  return root;
}

function report(...args) {
  return JSON.parse(execFileSync(process.execPath,[join(import.meta.dirname,"report-pulmu.mjs"),"--json",...args],
    {encoding:"utf8",windowsHide:true,stdio:"pipe"}));
}

const objectServices={
  RPC_OBJECT_WAIT:2, RPC_OBJECT_WAIT_ALERTABLE:57, RPC_RELEASE_SEMAPHORE:21,
  RPC_EVENT_CHANGE:16, RPC_RELEASE_MUTANT:20, RPC_PROCESS_TERMINATE:7,
};
objectServices.objectOperation=runInNewContext(
  readFileSync(new URL("../lib/browser/object-rpc.js",import.meta.url),"utf8")+"\nobjectOperation",objectServices);

test("Wine object requests keep independent results across deferred and immediate replies", () => {
  const source=readFileSync(new URL("../lib/browser/server-worker.js",import.meta.url),"utf8");
  const create=runInNewContext(source+"\ncreateObjectRequest",{amd64Libraries:[],amd64DeferredLibraries:[],...objectServices});
  const pending=0x103, log=[], memory=new Uint32Array(8);
  const owner={pid:37,sectionTable:{synchronize(){log.push("sync");}}};
  const first={tid:9,owner},second={tid:10,owner},dead={tid:17,owner};
  const server={
    memory, result(){ return 16; },
    liveThread(pid,tid) {assert.equal(pid,37);return tid!==17;},
    call(tid,op,handle,timeout) {
      log.push([tid,op,handle,timeout]);
      memory.set([op,handle,timeout,tid],4);
      return tid===9 ? pending : 0;
    },
  };
  let resume;
  const poll=()=>log.push("poll");
  const wait=(caller,status,finish)=>{
    assert.equal(caller,first);
    assert.equal(status,pending);
    resume=finish;
    poll();
  };
  const respond=(caller,status,result=[])=>log.push([caller.tid,status,...result]);
  const request=create(server,poll,wait,respond,pending);
  request(first,57,0xabc,0xffffffff);
  request(dead,16,3,4);
  request(second,21,1,7);
  memory.fill(0);
  resume(258);
  assert.deepEqual(log,[
    "poll",[9,57,0xabc,0xffffffff],"poll",
    [17,0xc000004b],
    "poll","sync",[10,21,1,7],[10,0,21,1,7,10],"poll",
    [9,258,57,0xabc,0xffffffff,9],
  ]);
});

test("scalar object requests reuse reply words only until the broker posts the status", async () => {
  const source=readFileSync(new URL("../lib/browser/process-worker.js",import.meta.url),"utf8");
  const data={cpuCompiler:true,tid:9,mailbox:new SharedArrayBuffer(284),
    userTime:new SharedArrayBuffer(16),jitNotifications:new SharedArrayBuffer(4),
    keyGeneration:new SharedArrayBuffer(4),windowGeneration:new SharedArrayBuffer(4)};
  const box=new Int32Array(data.mailbox);
  let acquire=0,release=0,sent=0,finished=false;
  const requests=[2,57,21,16,20,42,"fileOpen"].map((op,index)=>({
    op,handle:0xe123bcda+index,timeout:index===1 ? 0xffffffff : 0xc0000000+index,
  }));
  const status=[258,0xc0000008,0,0,0,0,0];
  const start=runInNewContext(source+"\nonmessage",{
    ...objectServices,importScripts(){},close(){},performance:{now:()=>0},
    createPulmuBaselineClient(){return {};},
    ProcessExecution:class {
      acquire(){++acquire;}
      release(){++release;}
    },
    postMessage(msg) {
      if (msg.error) assert.fail(msg.error);
      if (typeof msg!=="number" && msg.kind!=="request") return;
      assert.equal(Atomics.load(box,0),0);
      if (sent<5) {
        assert.equal(msg,requests[sent].op);
        assert.equal(box[2]>>>0,requests[sent].handle);
        assert.equal(box[3]>>>0,requests[sent].timeout);
      } else assert.equal(msg.message,requests[sent]);
      box.set([status[sent],sent,-1,0,7],1);
      ++sent;
      Atomics.store(box,0,1);
    },
    runExecutable(_module,_src,_out,{request,timing}) {
      timing.resume();
      const replies=requests.map(req=>request(req));
      for (const [index,reply] of replies.entries()) {
        assert.equal(reply.status,status[index]);
        assert.deepEqual([...reply.values],[index,0xffffffff,0,7]);
      }
      finished=true;
    },
  });
  await start({data});
  assert(finished);
  assert.deepEqual([acquire,release,sent],[7,8,7]);
});

test("object wait tracing attributes the wake before the completion microtask", () => {
  const worker=readFileSync(new URL("../lib/browser/server-worker.js",import.meta.url),"utf8");
  const create=runInNewContext(worker+"\ncreateObjectTimings",{amd64Libraries:[],amd64DeferredLibraries:[]});
  let at=0;
  const trace=create(()=>at);
  const waiter={owner:{pid:15},tid:20},signal={owner:{pid:15},tid:24};
  const rows=[{operation:"broker/57"},{operation:"broker/fileOpen"}];
  const calls=[];
  trace.enter(waiter,57);
  at=2;
  const resumed=trace.leave(waiter,true,s=>calls.push(s));
  at=9;
  trace.enter(signal,21);
  trace.wake(resumed);
  at=11;
  trace.leave(signal,false,s=>calls.push(s))(0);
  at=12;
  resumed(0);
  trace.enter(waiter,57);
  at=14;
  trace.leave(waiter,false,s=>calls.push(s))(0);
  trace.attach(waiter,rows);
  assert.deepEqual(calls,[0,0,0]);
  const report=structuredClone(rows[0].broker);
  assert.deepEqual(report,{immediate:1,deferred:1,serviceMs:4,pendingMs:7,resumeMs:3,
    wakes:[{source:"15/24/21",calls:1,ms:7,maxMs:7}]});
  assert.equal(rows[1].broker,undefined);
  trace.enter(waiter,57);
  const timed=trace.leave(waiter,true,s=>calls.push(s));
  at=18;
  trace.wake(timed);
  timed(258);
  assert.equal(rows[0].broker.deferred,1);
  trace.attach(waiter,rows);
  assert.equal(rows[0].broker.deferred,2);
  assert.equal(rows[0].broker.pendingMs,11);
  assert.equal(rows[0].broker.wakes[1].source,"status/258");
  for (let tid=100;tid<200;++tid) {
    trace.enter(waiter,57);
    const finish=trace.leave(waiter,true,()=>{});
    trace.enter({...signal,tid},21);
    trace.wake(finish);
    trace.leave(signal,false);
    finish(0);
  }
  trace.attach(waiter,rows);
  const {wakes,deferred}=rows[0].broker;
  assert.equal(wakes.length,65);
  assert.equal(wakes.at(-1).source,"other");
  assert.equal(wakes.reduce((n,w)=>n+w.calls,0),deferred);
  trace.restart(waiter);
  const fresh=[{operation:"broker/57"}];
  trace.attach(waiter,fresh);
  assert.equal(fresh[0].broker,undefined);
  trace.enter(waiter,57);
  at=23;
  trace.leave(waiter,false);
  trace.attach(waiter,fresh);
  assert.equal(fresh[0].broker.immediate,1);
  assert.equal(fresh[0].broker.deferred,0);
  assert.equal(fresh[0].broker.serviceMs,5);
});

test("CPU trace reports completed broker waits per operation and keeps them with the detailed snapshot", async t=>{
  // Exercise the actual classic worker with a synchronous mailbox. Mapping
  // reacquisition takes 20ms and is deliberately outside the broker time.
  const source=readFileSync(new URL("../lib/browser/process-worker.js",import.meta.url),"utf8");
  for (const tracePulmu of [false,true]) {
    const data={cpuCompiler:true,tracePulmu,tid:9,mailbox:new SharedArrayBuffer(288),
      userTime:new SharedArrayBuffer(16),jitNotifications:new SharedArrayBuffer(4),
      keyGeneration:new SharedArrayBuffer(4),windowGeneration:new SharedArrayBuffer(4)};
    const replies=new Int32Array(data.mailbox), target={}, trace=collectPulmu(target);
    const reports=[];
    let now=0, finished=false;
    const start=runInNewContext(source+"\nonmessage",{
      importScripts(){},close(){},...objectServices,
      performance:{now:()=>now},createPulmuBaselineClient(){return {};},
      ProcessExecution:class {
        acquire(){now+=20;}
        release(){}
      },
      postMessage(event) {
        if(event.kind==="request") {
          now+=event.message.delay;
          Atomics.store(replies,0,1);
        } else if(event.kind==="pulmuStats") {
          const row=structuredClone({...event,group:1,pid:4,tid:9});
          reports.push(row);
          trace(row);
        } else if(event.error) assert.fail(event.error);
      },
      runExecutable(_module,_file,_print,{request,jit,timing}) {
        assert.equal(!!jit.traceCpu,tracePulmu);
        assert.equal(!!timing.waits,tracePulmu);
        timing.resume();
        const send=entries=>jit.traceCpu?.({kind:"pulmuStats",calls:1n,retired:1n,
          charged:1n,tier4Retired:0n,builtinCalls:0n,misses:0n,
          entries,timings:Array.from({length:31},()=>({samples:0,ns:0}))});
        // A local cache hit needs no broker round trip.
        request({op:"getKeyboardState",key:1});
        request({op:"fileOpen",path:"ignore",delay:8});
        request({op:"fileOpen",path:"different",delay:2});
        request({op:42,delay:17});
        send([]);
        request({op:"fileOpen",path:"later",delay:9});
        send(undefined);
        assert.equal(timing.elapsed(),0);
        finished=true;
      },
    });
    await start({data});
    assert(finished);
    if(!tracePulmu) {
      assert.equal(reports.length,0);
      continue;
    }
    const waits=[{operation:"broker/fileOpen",calls:2,ms:10,maxMs:8},
      {operation:"broker/42",calls:1,ms:17,maxMs:17}];
    assert.equal(reports.length,2);
    assert.deepEqual(reports[0].hostWaits,waits);
    assert.equal(reports[1].hostWaits,undefined);
    const snapshot=target.pulmuSnapshot();
    const [{thread,hostWaits}]=snapshot.threads;
    assert.deepEqual(hostWaits,waits);
    const path=join(fixture(t),"worker-waits.json");
    writeFileSync(path,JSON.stringify(snapshot));
    assert.deepEqual(report("--trace",path,"--timings").hostWaits,[
      {thread,...waits[1],meanMs:17,service:"RPC_WARP_QUERY_RESOURCE"},{thread,...waits[0],meanMs:5},
    ]);
  }
});

test("broker summaries keep signal identities distinct from timeouts and other worker groups", t=>{
  const path=join(fixture(t),"wake.json");
  const thread="9/10/11",operation="broker/57";
  const broker={immediate:1,deferred:2,serviceMs:0.5,pendingMs:17,resumeMs:1,
    wakes:[{source:"status/258",calls:1,ms:3,maxMs:3},{source:"10/16/21",calls:1,ms:14,maxMs:14}]};
  writeFileSync(path,JSON.stringify({stats:{},entries:[],threads:[{
    thread,cpuMs:10,charged:"0",retired:"0",hostWaits:[{operation,calls:3,ms:21,maxMs:15,broker}],
    timings:Array.from({length:31},()=>({samples:0,ns:0})),
  }]}));
  const {hostWaits,wakeSources}=report("--trace",path,"--timings");
  const service="RPC_OBJECT_WAIT_ALERTABLE";
  assert.deepEqual(hostWaits,[{thread,operation,service,calls:3,ms:21,maxMs:15,meanMs:7,
    immediate:1,deferred:2,serviceMs:0.5,pendingMs:17,resumeMs:1}]);
  assert.deepEqual(wakeSources,[
    {thread,operation,service,...broker.wakes[1],waker:"9/10/16",signal:"RPC_RELEASE_SEMAPHORE"},
    {thread,operation,service,...broker.wakes[0]},
  ]);
});

test("the baseline report averages latencies over used bodies and keeps unused work", t=>{
  const thread="1/8/12";
  const path=join(fixture(t),"latency.json");
  const single={functions:4,executed:3,bytes:48,unusedBytes:6,compileMs:11,unusedCompileMs:2,
    firstMs:108,waitMs:72,withinFrame:1,cached:1};
  const pending={functions:1,executed:0,bytes:7,unusedBytes:7,compileMs:3,unusedCompileMs:3,
    firstMs:0,waitMs:0,withinFrame:0,cached:0};
  const usage={functions:7,called:4,wasmBytes:57,baselines:{single,pending}};
  writeFileSync(path,JSON.stringify({stats:{},entries:[],threads:[{
    thread,cpuMs:10,charged:"12",retired:"10",usage,
    timings:Array.from({length:31},()=>({samples:0,ns:0})),
  }]}));
  const {baselines,translations}=report("--trace",path,"--timings");
  assert.deepEqual(baselines,[
    {thread,group:"single",...single,unused:1,meanFirstMs:36,meanWaitMs:24},
    {thread,group:"pending",...pending,unused:1,meanFirstMs:null,meanWaitMs:null},
  ]);
  assert.equal(translations[0].baselines,undefined);
  assert.equal(translations[0].called,4);
});

test("linked timing estimates use local clock cost and leave unsampled images unpriced", t=>{
  const path=join(fixture(t),"trace.json");
  function worker(thread,clock) {
    const timings=Array.from({length:31},()=>({samples:0,ns:0}));
    timings[1]={calls:50000,samples:100,retired:900,ns:6000};
    timings[10]={samples:50,ns:500};
    timings[30]={samples:100,ns:clock*100};
    return {thread,timings,charged:"9007199254740994",retired:"9007199254740992",cpuMs:10,serviceMs:2,installMs:1};
  }
  const a={thread:"A",image:"x.dll",tier:"tier1",calls:"25000",retired:"50000",
    timing:{samples:50,ns:3000,retired:450}};
  writeFileSync(path,JSON.stringify({threads:[{...worker("A",20),usage:{functions:20,called:16,wasmBytes:823,engineBytes:65536},
    transfers:{load1:0,store8:3,load16:4,split:1,pageFaults:1,tagHits:4,readOnlyHits:2,samePage:2,
      probeReadHits:3,probeReadMisses:1,probeBothHits:0,probeBothMisses:2,
      restores:8,saves:6,loaded:88,stored:60,carriedSlots:42,
      samples:300,sampleRuns:5,sampleSteps:25,sampleReturns:1,completedLoops:2,loopTrips:9,maxTrips:6,selfWork:21}},worker("B",40)],
    entries:[a,a,{...a,thread:"B"},{...a,image:"y.dll",timing:undefined}]}));
  const result=report("--trace",path,"--timings");
  assert.equal(result.workers[0].interpreted,"2");
  assert.deepEqual(result.registers,[{thread:"A",restores:8,saves:6,loaded:88,stored:60,
    carriedSlots:42,slotsPerRestore:11,slotsPerSave:10}]);
  assert.deepEqual(result.addressGuards,[
    {thread:"A",access:"Read",hits:3,misses:1,checks:4,hitPercent:75},
    {thread:"A",access:"Both",hits:0,misses:2,checks:2,hitPercent:0},
  ]);
  assert.equal(result.outlinedMoves.length,1);
  assert.equal(result.translations[0].calledPercent,80);
  assert.equal(result.translations[0].engineBytes,65536);
  assert.deepEqual(result.replay,[{thread:"A",completedLoops:2,loopTrips:9,maxTrips:6,selfWork:21,
    meanTrips:4.5,sampleRuns:5,sampleSteps:25,sampleReturns:1}]);
  assert.equal(result.outlinedMoves[0].attempts,7);
  assert.equal(result.outlinedMoves[0].hitPercent,80);
  assert.equal(result.outlinedMoves[0].readOnlyHits,2);
  assert.deepEqual(result.bodies.map(b=>b.estimatedMs),[2,1]);
  assert.deepEqual(result.images.map(b=>b.estimatedMs),[2,0.5,null]);
  assert.deepEqual(result.transfers[0],{thread:"A",from:"tier1",to:"tier0",samples:50,avgNs:0});
  assert.equal(report("--trace",path,"--timings","--limit","1").workers.length,1);
  assert.throws(()=>report("--trace",path,"--timings","--since",path));
});

test("Tier 0 retirement counts include unlinked work and keep pending execution separate",t=>{
  const path=join(fixture(t),"trace.json");
  const timings=Array.from({length:31},()=>({samples:0,ns:0}));
  const worker={timings,charged:"128",retired:"48",transfers:{directCalls:10,directRetired:80,
    leaseAttempts:22,leaseRetired:56,leaseContended:3,
    prepared:72,warm1:1,warm4:2,warm16:3,warm64:4,warm256:5,warm512:6,warm1024:7,warm2048:24,
    splitExits:2,splitRetired:1,splitRetryMs:0.5,splitEligible:1,splitRecompiled:1,splitCompileMs:0.25,
    guardExits:3,guardRetired:3,guardRetryMs:4,guardEligible:2,guardRecompiled:0,guardCompileMs:0,guardRestored:1,
    factExits:2,factRedirected:1,factAvailable:2,factShort:0,factAttempts:2,factRetired:2,factStalled:1,factAgain:1,
    x87Exits:1,x87Retired:4,x87RetryMs:0.125,x87Eligible:1,x87Recompiled:0,x87CompileMs:0,
    budgetExits:7,budgetRetired:11,budgetRetryMs:0.1,
    directSteps:3,handlerAttempts:4,revisits:4,revisited:32,pendingPrepared:20,decodeBlocks:12,decodeSteps:100,decodeDeopt:2}};
  writeFileSync(path,JSON.stringify({threads:[{...worker,thread:"A"},{...worker,thread:"B",
    charged:"0",retired:"0",transfers:{directCalls:0,directRetired:0,liftedAttempts:2}}],entries:[]}));
  const {tier0,workers,warmup,retries}=report("--trace",path,"--timings");
  assert.deepEqual(retries,[
    {thread:"A",reason:"budget",exits:7,retired:11,retryMs:0.1},
    {thread:"A",reason:"guard",exits:3,retired:3,retryMs:4,eligible:2,recompiled:0,compileMs:0,restored:1,
      facts:2,redirected:1,available:2,short:0,attempts:2,stalled:1,again:1,tier1:2,tier0:1},
    {thread:"A",reason:"split",exits:2,retired:1,retryMs:0.5,eligible:1,recompiled:1,compileMs:0.25},
    {thread:"A",reason:"x87",exits:1,retired:4,retryMs:0.125,eligible:1,recompiled:0,compileMs:0},
  ]);
  assert.deepEqual(warmup,[{thread:"A",prepared:72,pendingPrepared:20,warm1:1,warm4:2,warm16:3,
    warm64:4,warm256:5,warm512:6,warm1024:7,warm2048:24}]);
  assert.deepEqual(workers.map(row=>row.handlerAttempts),[4,2]);
  assert.deepEqual(workers.map(row=>[row.leaseAttempts,row.leaseRetired,row.leaseContended]),
    [[22,56,3],[undefined,undefined,undefined]]);
  assert.deepEqual(tier0[0],{thread:"A",calls:10,retired:80,perCall:8,
    linkedCalls:4,linkedRetired:32,pendingPrepared:20,pendingPercent:25,
    general:3,decodeBlocks:12,decodeSteps:100,decodeDeopt:2});
  assert.equal(tier0[1].perCall,null);
  assert.equal(tier0[1].pendingPercent,null);
});

test("compiler reports keep per-tier passes and rejection reasons stable across snapshots",t=>{
  const target={}, send=collectPulmu(target);
  const record=(tier,metrics)=>send({kind:"pulmuJob",tier,elapsed:2,subscribers:3,outcome:"built",
    metrics:{timings:{prepare:0.2,emit:0.5},browserMs:0.25,queueMs:0.5,wasmBytes:512,
      frameInputs:11,frameOutputs:6,wasmLocals:49,...metrics}});
  record("tier1",{mixedBlocks:5,mixedCold:18,cachedMixed:2,workerStarts:1,startupMs:8.2,coldJobs:1,
    preparedModules:1,entrySetupMs:0.1});
  record("tier3",{blocks:32,weightedBlocks:24,sampledBranches:7,sampledIndirect:4,preferredPaths:9,
    regionBlocks:12,regionAdvised:11,regionWeighted:6,regionPaths:3,
    profiledReadGroups:2,profiledWriteGroups:1,profiledSections:3,profiledChecksSaved:9,
    advisedBlocks:17,mixedBlocks:2,mixedAddress:7,shortLoops:2,unrolledLoops:1,unrolledDeadWrites:4});
  const stats=target.pulmuStats();
  record("tier1",{mixedCold:100});
  assert.equal(stats.compilation.jobs,2);
  assert.equal(stats.compilation.subscribers,6);
  assert.equal(stats.compilationByTier.tier1.timings.prepare,0.2);
  const path=join(fixture(t),"trace.json");
  const timings=Array.from({length:31},()=>({samples:0,ns:0}));
  writeFileSync(path,JSON.stringify({threads:[{thread:"A",timings,charged:"8",retired:"8"}],entries:[],stats}));
  const rows=report("--trace",path,"--timings");
  assert.deepEqual(rows.generation.map(r=>[r.tier,r.jobs,r.subscribers,r.wasmBytes,r.emitMs,r.frameInputs]),
    [["tier1",1,3,512,0.7,11],["tier3",1,3,512,0.7,11]]);
  assert.deepEqual(rows.passes.map(r=>[r.cachedMixed,r.unrolledLoops,r.unrolledDeadWrites]),[[2,0,0],[0,1,4]]);
  assert.deepEqual(rows.passes.map(r=>[r.profiledReadGroups,r.profiledWriteGroups,r.profiledSections,r.profiledChecksSaved]),
    [[0,0,0,0],[2,1,3,9]]);
  assert.deepEqual(rows.profileCoverage,[{tier:"tier3",blocks:32,weightedBlocks:24,weightedPercent:75,
    sampledBranches:7,sampledIndirect:4,preferredPaths:9,advisedBlocks:17,mixedBlocks:2,mixedPercent:6.25,
    profiledGroups:6,profiledGroupPercent:18.75,
    regionBlocks:12,regionAdvised:11,regionWeighted:6,regionPaths:3,regionWeightedPercent:50}]);
  assert.deepEqual(rows.generation.map(r=>[r.workerStarts,r.startupMs,r.coldJobs]),[[1,8.2,1],[0,0,0]]);
  assert.deepEqual(rows.generation.map(r=>[r.preparedModules,r.entrySetupMs,r.browserMs]),[[1,0.1,0.25],[0,0,0.25]]);
  assert.deepEqual(rows.skipped,[
    {tier:"tier1",pass:"mixed",reason:"mixedCold",count:18},
    {tier:"tier3",pass:"mixed",reason:"mixedAddress",count:7},
    {tier:"tier3",pass:"countdown",reason:"shortLoops",count:2},
  ]);
  delete stats.compilationByTier;
  writeFileSync(path,JSON.stringify({threads:[{thread:"A",timings,charged:"8",retired:"8"}],entries:[],stats}));
  const legacy=report("--trace",path,"--timings");
  assert.equal(legacy.generation[0].tier,"all");
  assert.equal(legacy.generation[0].wasmBytes,1024);
});

test("dispatch bins use installation order and count each called function once per thread", t=>{
  const path=join(fixture(t),"trace.json");
  const timings=Array.from({length:31},()=>({samples:0,ns:0}));
  const threads=["A","B"].map(thread=>({thread,timings,charged:"10",retired:"10"}));
  const entry=(bodyId,linkIndex,n,thread="A")=>({thread,bodyId,linkIndex,calls:String(n),retired:String(n),
    tier:"tier1",links:5,bodyBytes:500});
  const entries=[entry(0,0,4),entry(0,2,11),entry(6,1,5),entry(0,0,8,"B"),entry(9,0,0)];
  writeFileSync(path,JSON.stringify({threads,entries}));
  const {dispatch}=report("--trace",path,"--timings");
  assert.equal(dispatch.length,2);
  assert.deepEqual(dispatch[0],{thread:"A",tier:"tier1",range:"4-7",functions:2,entered:3,
    wasmBytes:1000,calls:"20",retired:"20",firstPercent:20,hottestPercent:80});
  assert.equal(dispatch[1].firstPercent,100);
});

test("dispatch weights frame transfers by calls with a known layout", t=>{
  const path=join(fixture(t),"trace.json");
  const entry=(bodyId,n,layout={})=>({thread:"A",bodyId,linkIndex:0,calls:String(n),retired:String(n),
    tier:"tier1",links:5,bodyBytes:500,...layout});
  const entries=[entry(0,3,{frameInputs:12,frameOutputs:6,wasmLocals:300}),
    entry(4,1,{frameInputs:4,frameOutputs:0,wasmLocals:60}),entry(8,4)];
  const timings=Array.from({length:31},()=>({samples:0,ns:0}));
  writeFileSync(path,JSON.stringify({threads:[{thread:"A",timings,charged:"8",retired:"8"}],entries}));
  const {dispatch:[group]}=report("--trace",path,"--timings");
  assert.equal(group.calls,"8");
  assert.equal(group.layoutCalls,"4");
  assert.equal(group.layoutPercent,50);
  assert.equal(group.readsPerCall,10);
  assert.equal(group.writesPerCall,4.5);
  assert.equal(group.localsPerCall,240);
});

test("pack coverage distinguishes host shortcuts, mixed tiers, active pages and unserved blocks", t=>{
  const runtime=fixture(t), path=join(runtime,"trace.json");
  const image={name:"test.dll",functions:[{rva:4096,end:4128,names:["loop"]}],
    pages:[{base:4096,entries:[0,16],missing:[16]}]};
  const variant={name:"alternate/TEST.DLL",functions:[],pages:[{base:8192,entries:[0],missing:[]}]};
  writeFileSync(join(runtime,"tests/pulmu-libraries.json"),JSON.stringify({images:[image,variant]}));
  const entry=(rva,cache,retired,image="TEST.DLL")=>({image,rva,cache,calls:"1",retired,tier:cache?"tier4":"tier1"});
  writeFileSync(path,JSON.stringify({entries:[
    entry(4096,"aot",12),entry(4096,undefined,2,"test.dll"),entry(4112,undefined,8),
    entry(4150,"host",900),entry(8192,undefined,2),entry(12288,"aot",300,"ignored.dll"),
    entry(10,undefined,80,""),{...entry(12288,"aot",0),calls:"0"},
  ]}));
  const result=report("--coverage","--trace",path,"--runtime",runtime,"--limit","2","--dll","test");
  assert.deepEqual(result.total,{image:"Total",pages:2,planned:2,hitPages:1,entries:3,hitEntries:1,
    calls:"4",hits:"1",retired:"24",aot:"12",percent:50});
  assert.equal(result.host,"900");
  assert.equal(result.unattributed,"80");
  assert.deepEqual(result.unserved,[
    {image:"test.dll",rva:"0x1010",plan:"excluded",fn:"loop",missed:"8"},
    {image:"test.dll",rva:"0x1000",plan:"root",fn:"loop",missed:"2"},
  ]);
  writeFileSync(join(runtime,"pulmu-application.json"),JSON.stringify({only:true,images:[]}));
  const isolated=report("--coverage","--trace",path,"--runtime",runtime);
  assert.equal(isolated.total.planned,0);
  assert.equal(isolated.unserved[0].plan,"image");
});

test("pass comparisons rotate tiers, discard warmup and keep a paired set of translations", () => {
  const order = [], runs = new Map();
  const result = comparePasses(["a","b","c"],"tier1",2,(source,variant) => {
    order.push(variant);
    const key = source+variant;
    const round = runs.get(key) ?? 0;
    runs.set(key,round+1);
    if (source === "b" && variant === "tier4" && round === 2) return null;
    // A pass can change the emitted bytes without changing their length.
    const wasm = Uint8Array.of(source === "c" && variant === "tier3" ? 1 : 0);
    return {wasm,metrics:{live:1,timings:{lift:round || 100,emit:variant === "tier4" ? 1 : 2}}};
  });
  assert.deepEqual(order.slice(0,9),["tier1","tier3","tier4","tier3","tier4","tier1","tier4","tier1","tier3"]);
  assert.deepEqual(result,{tier:"tier1",rounds:2,entries:2,excluded:1,stageMs:{lift:3,emit:4},rows:[
    {tier:"tier1",changed:0,wasmBytes:2,live:2,compilerMs:7},
    {tier:"tier3",changed:1,wasmBytes:2,live:2,compilerMs:7},
    {tier:"tier4",changed:0,wasmBytes:2,live:2,compilerMs:5},
  ]});
  const perEntry=comparePasses(["x"],"tier2",1,()=>({wasm:Uint8Array.of(0),metrics:{timings:{}}}));
  assert.deepEqual(perEntry.rows.map(row=>row.tier),["tier2","tier1","tier3","tier4"]);
  assert.throws(() => comparePasses(["x"],"tier4",1,() => null),/No packed/);
});

test("reject invalid pass options before attempting a build", () => {
  assert.throws(() => report("--passes","--trace","path"),/--passes requires/);
  assert.throws(() => report("--tier","tier4"),/require --passes/);
  assert.throws(() => report("--passes","--tier","tier5"),/Unknown Pulmu tier/);
  assert.throws(() => report("--passes","--rounds","0"),/positive integer/);
});

test("the DLL inventory counts PE32 and AMD64 roots, including uncompiled entries", t => {
  const dir = fixture(t);
  const functions = [{rva:0x1000},{rva:0x1010}];
  const pages = [{base:0x1000,entries:[0,16,20],missing:[16]}];
  const stats = {exports:1,unwind:0,trained:1,discovered:0,blocks:4};
  const images = [{name:"a.dll",longMode:true,functions,pages,stats:{...stats,unwind:1}},
    {name:"b.dll",longMode:false,functions,pages,stats}];
  writeFileSync(join(dir,"tests/pulmu-libraries.json"),JSON.stringify({images}));
  const {rows,total} = report("--runtime",dir);
  assert.equal(rows.length,2);
  assert.deepEqual(total,{image:"Total",i386:1,amd64:1,functions:4,exports:2,unwind:1,
    pages:2,entries:6,aot:4,missed:2,trained:2,discovered:0,blocks:8});
  assert.equal(report("--runtime",dir,"--dll","A.DLL").total.entries,3);
});

test("worker traces count each RVA once per image and exclude dynamic traces from AOT instructions", t => {
  const path = join(fixture(t),"pulmu.json");
  const a = {image:"lib.dll",tier:"tier4",rva:16,retired:"9007199254740993",calls:"25",misses:"2",
    traced:"42",elapsed:6.5};
  const packs = {files:["regular.bin","extra.bin"],extra:1,compressed:100,size:240,elapsed:12};
  writeFileSync(path,JSON.stringify({stats:{retired:"27021597764222982",packs},
    entries:[a,{...a,tier:"tier1"},{...a,image:"app.exe",elapsed:17}]}));
  assert.equal(report("--trace",path,"--dll","app.exe").unattributed,"3");
  assert.deepEqual(report("--trace",path,"--dll","app.exe").packs,packs);
  const {rows,total} = report("--trace",path);
  assert.equal(rows[0].image,"app.exe");
  assert.equal(rows[1].entries,1);
  assert.deepEqual(total,{image:"Total",entries:2,calls:"75",misses:"6",retired:"27021597764222979",
    aot:"18014398509481902",traces:"126",workerMs:30});
});

test("snapshot differences keep replaced entries distinct, drop idle rows and omit all-time maxima", t => {
  const dir = fixture(t), target = {}, collect = collectPulmu(target);
  let rows;
  const save = name => {
    const path = join(dir,name+".json");
    // Retain the fields of previously recorded traces as an on-disk fixture.
    const data=target.pulmuSnapshot();
    for (const entry of data.entries) {
      const {traced,skipped}=rows[entry.instance];
      entry.traced=String(traced);
      if (skipped) entry.skipped=String(skipped);
    }
    writeFileSync(path,JSON.stringify(data));
    return path;
  };
  const row = {pc:0x140000100n,rva:0x100,image:"app.exe",tier:"tier4",calls:2n,misses:1n,
    retired:9007199254740993n,traced:0n,elapsed:5,longest:8n};
  const second = {...row,cache:"disk",elapsed:2};
  const reportRows = entries => {
    rows=entries;
    collect({kind:"pulmuStats",group:1,pid:4,tid:8,
      entries:entries.map(({elapsed,...entry},instance) => ({...entry,instance,timing:{ns:elapsed*1e6}})),
      charged:1n,retired:entries.reduce((n,r)=>n+r.retired,0n),
      calls:0n,builtinCalls:0n,misses:0n,tier4Retired:0n,final:false});
  };
  reportRows([row,second]);
  const start = save("start");
  reportRows([row,{...second,retired:second.retired+18n,calls:4n,traced:3n,elapsed:9},
    {...row,tier:"tier1",retired:5n,traced:1n,skipped:3n,elapsed:3}]);
  const end = save("end");
  const result = report("--trace",end,"--since",start,"--functions");
  assert.equal(result.unattributed,"0");
  assert.ok(result.intervalMs>=0);
  assert.deepEqual(result.total,{image:"Total",instances:2,disk:1,skipped:"3",shortBudget:"0",
    calls:"4",misses:"1",retired:"23",aot:"15",traces:"4",workerMs:10});
  assert.deepEqual(result.rows.map(r=>[r.tier,r.instances,r.workerMs]),[["tier4",1,7],["tier1",1,3]]);
  assert.equal(report("--trace",end,"--since",start).total.entries,1);
  const idle = report("--trace",end,"--since",end,"--functions");
  assert.equal(idle.intervalMs,0);
  assert.equal(idle.total.retired,"0");
  assert.equal(idle.total.instances,0);
  assert.deepEqual(idle.rows,[]);
  assert.throws(()=>report("--trace",start,"--since",end));
  const other = {};
  collectPulmu(other);
  writeFileSync(start,JSON.stringify(other.pulmuSnapshot()));
  assert.throws(()=>report("--trace",end,"--since",start),/same session/);
});

test("function reports combine threads, keep tiers separate and rank full-width counters before limiting", t => {
  const path = join(fixture(t),"pulmu.json");
  const a = {image:"lib.dll",tier:"tier3",rva:0xab,retired:"12",calls:"1",misses:"9007199254740992",
    traced:"2",elapsed:0.5,longest:"3",cache:"disk",skipped:"3",shortBudget:"1"};
  writeFileSync(path,JSON.stringify({entries:[{...a,tier:"tier1"},a,{...a,cache:"memory",misses:"1",longest:"12"},
    {...a,rva:0x10,retired:"40",misses:"2",elapsed:20}]}));
  const {rows,total} = report("--trace",path,"--functions","--sort","misses","--limit","1");
  assert.deepEqual(rows,[{image:"lib.dll",rva:"0xab",tier:"tier3",instances:2,disk:1,longest:"12",
    skipped:"6",shortBudget:"2",calls:"2",misses:"9007199254740993",retired:"24",aot:"0",traces:"4",workerMs:1}]);
  assert.deepEqual(total,{image:"Total",instances:4,disk:3,longest:"12",
    skipped:"12",shortBudget:"4",calls:"4",misses:"18014398509481987",retired:"76",aot:"0",traces:"8",workerMs:21.5});
  assert.equal(report("--trace",path,"--functions").rows[0].rva,"0x10");
});
