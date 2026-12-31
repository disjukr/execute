// SPDX-License-Identifier: MIT
import {startupReport} from "./report-pulmu-reuse.mjs";
import {test} from "node:test";
import assert from "node:assert/strict";
import {mkdirSync,mkdtempSync,readFileSync,rmSync,writeFileSync} from "node:fs";
import {createHash} from "node:crypto";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {createPulmuPacks} from "../pulmu/tier3/pack/packs.mjs";
import {samePulmuPage} from "../pulmu/runtime/memory/page-key.mjs";
import {configureStudy,createStudy,encodeStudy,loadStudy,markStudy,reuseKeys,saveStudy} from "./pulmu-reuse.mjs";
import {prepareEngine,promotionPolicy} from "./bench-cpu.mjs";

const baseline={tier:"tier1",longMode:false,shared:2,maximum:1n<<34n,entries:[8],
  key:"baseline/layout/8",coverage:"layout",bytes:Uint8Array.of(4,8,1)};
const foreign={...baseline,bytes:Uint8Array.of(9,8,1)};
const path={...baseline,tier:"tier2",key:"path/entry/shape",windows:[{}],entries:[-4n,0n]};
const wasm=Buffer.from("0061736d01000000","hex");
function record(m) {
  return {tier:m.tier,keys:reuseKeys(m),wide:!!m.windows,starts:m.entries.map(String),compileMs:4,
    source:Buffer.from(m.bytes).toString("base64"),wasm:wasm.toString("base64")};
}
const study=()=>encodeStudy([["app@lib",{key:"example"}]],
  [foreign,baseline,baseline,path].map(record),"training-id",1);

function setup({indexes=study().manifest.indexes,assets=study().assets,detailed=true}={}) {
  const events=[],prepared=[],fetches=[];
  const service=createStudy(indexes,createPulmuPacks,samePulmuPage,reuseKeys,m=>prepared.push(m),
    e=>events.push(e),detailed,name=>{
      fetches.push(name);
      return new Response(assets.get(name));
    });
  function send(m) {
    return new Promise(resolve=>service.submit(m,resolve,message=>resolve({miss:message})));
  }
  return {events,prepared,fetches,service,send};
}

test("study modes keep page promotion on, async control keeps it off",()=>{
  for (const mode of ["learn","reuse-profile","reuse-tier1","reuse-tier2","promote"])
    assert.equal(promotionPolicy(mode),true);
  assert.equal(promotionPolicy("worker"),false);
  assert.throws(()=>prepareEngine("x=reuse-tier3=runtime"),/Expected --engine/);
});

test("isolated seeds bind the build, select only requested assets and detect damage",t=>{
  const scratch=mkdtempSync(join(tmpdir(),"pulmu-reuse-test-"));
  t.after(()=>rmSync(scratch,{recursive:true,force:true}));
  const dir=join(scratch,"reuse");
  saveStudy(dir,study());
  assert.throws(()=>loadStudy(dir,"other","profile"),/exact game/);
  const a=loadStudy(dir,"training-id","profile");
  const b=loadStudy(dir,"training-id","tier1");
  const c=loadStudy(dir,"training-id","tier2");
  assert.deepEqual([a.assets.size,b.assets.size,c.assets.size],[1,4,6]);
  assert.equal(a.seed,b.seed);
  assert.equal(c.seed,b.seed);
  assert.equal(c.summary.tier1.records,2);
  writeFileSync(join(dir,"pulmu-study-tier2-0.bin"),"corrupt");
  assert.throws(()=>loadStudy(dir,"training-id","tier2"),/Changed study file/);
  assert.equal(loadStudy(dir,"training-id","tier1").seed,b.seed);
});

test("each browser launch saves its own startup boundary even when a study is reused",async t=>{
  const root=mkdtempSync(join(tmpdir(),"pulmu-launch-test-"));
  t.after(()=>rmSync(root,{recursive:true,force:true}));
  const dir=join(root,"seed");
  mkdirSync(join(root,"assets"));
  writeFileSync(join(root,"assets","pe.js"),"runtime");
  const sha=text=>createHash("sha256").update(text).digest("hex");
  const seed=study();
  seed.manifest.identity=sha(["ht","inputs","build",sha("runtime")].join("/"));
  saveStudy(dir,seed);
  const server=["function submitCompile(slot, message, receive) {",
    "if (result && !result.cache) remember(coverage,bytes,result);",
    "cache.profiles?.(scope)??[]","}"].join("\n");
  const engine={root,trainingSha256:"build",config:{mode:"reuse-tier1"},
    override:new Map([["server-worker.js",Buffer.from(server)]])};
  const launch=configureStudy(engine,"ht",{input:"inputs",from:dir,detailed:false});
  function browser(timeOrigin) {
    let captures=0;
    return async method=>{
      if (method==="Page.addScriptToEvaluateOnNewDocument") return;
      assert.equal(method,"Runtime.evaluate");
      assert.equal(++captures,1);
      return {result:{value:{timeOrigin,end:25000,events:[
        {type:"enabled",tier:"profile",levels:["profile","tier1"]},
        {type:"profile",tier:"profile",records:2},
        {type:"hit",tier:"tier1",slot:timeOrigin},
      ]}}};
    };
  }
  const a=browser(100),b=browser(200);
  await launch.install(a);
  await launch.stage(a,"board");
  await launch.install(b);
  await launch.stage(b,"prompt");
  await launch.stage(b,"board");
  await launch.stage(b,"board");
  for (const [call,origin] of [[b,200],[a,100]]) {
    const out=join(root,String(origin));
    mkdirSync(out);
    await launch.save(call,out);
    const saved=JSON.parse(readFileSync(join(out,"reuse.json")));
    assert.equal(saved.timeOrigin,origin);
    assert.equal(saved.events.at(-1).slot,origin);
    await assert.rejects(launch.save(call,out),/Missing startup boundary/);
  }
  const stale=browser(100);
  await launch.install(stale);
  await assert.rejects(launch.stage(stale,"board"),/Duplicate startup origin/);
});

test("profiles use the trained scope, cold tiers never request missing packs",async()=>{
  const {profile}=study().manifest.indexes;
  const {service,send,fetches}=setup({indexes:{profile}});
  assert.deepEqual(await service.profiles("app@lib"),[{key:"example"}]);
  assert.deepEqual(await service.profiles("other@lib"),[]);
  assert.ok((await send(baseline)).miss);
  assert.ok((await send(path)).miss);
  assert.deepEqual(fetches,[profile.name]);
});

test("replay checks all bytes after collisions and joins equivalent baseline labels only",async()=>{
  const {send,prepared,events}=setup();
  const copy=new Uint8Array(baseline.bytes);
  const pending=send({...baseline,key:"new hints",bytes:copy});
  copy.fill(0);
  const result=await pending;
  assert.equal(result.tier,1);
  assert.equal(result.compileMs,4);
  assert.equal(prepared[0],result.module);
  assert.deepEqual(events.filter(e=>e.type==="hit").map(e=>e.slot),[2]);
  assert.equal((await send(baseline)).module,result.module);
  for (const changes of [{longMode:true},{shared:1},{maximum:0n},{atomicEpoch:true},
    {entries:[9]},{bytes:Uint8Array.of(4,8,0)},{windows:[{}]},{tier:"tier2"}])
    assert.ok((await send({...baseline,...changes})).miss);
});

test("wide promotions require the same layout and preserve negative entry offsets",async()=>{
  const {send,prepared}=setup();
  const hit=await send(path);
  assert.deepEqual(hit.starts,[-4n,0n]);
  assert.equal(hit.tier,2);
  assert.deepEqual(prepared,[]);
  assert.ok((await send({...path,key:"other edges"})).miss);
  assert.ok((await send({...path,entries:[0n,1n]})).miss);
});

test("corrupt index, damaged shard and failed preparation return the original compile request",async()=>{
  for (const name of ["pulmu-study-tier1.bin","pulmu-study-tier1-1.bin"]) {
    const {assets}=study();
    assets.get(name)[0]^=1;
    const {events,send}=setup({assets});
    assert.deepEqual((await send(baseline)).miss,baseline);
    assert.ok(events.some(e=>e.type==="error"));
  }
  const {manifest:{indexes},assets}=study();
  const replay=createStudy(indexes,createPulmuPacks,samePulmuPage,reuseKeys,()=>{throw Error("bad import");},
    ()=>{},false,name=>new Response(assets.get(name)));
  const request=await new Promise(resolve=>replay.submit(baseline,resolve,resolve));
  assert.deepEqual(request,baseline);
});

test("the diagnostic marker is a custom section on a separate module",()=>{
  const tagged=markStudy(wasm,500);
  assert.deepEqual(WebAssembly.Module.customSections(new WebAssembly.Module(wasm),"study"),[]);
  const [id]=WebAssembly.Module.customSections(new WebAssembly.Module(tagged),"study");
  assert.equal(new DataView(id).getUint32(0,true),500);
});

test("startup reports deduplicate repeated installs and count bytes not yet used",()=>{
  const {manifest:{summary}}=study();
  const hit={tier:"tier1",type:"hit",slot:2,at:1018,bytes:8,compileMs:1};
  const usage={slot:2,installedAt:1021,firstAt:1024,bytes:8};
  const report=startupReport({mode:"reuse-tier1",timeOrigin:1000,summary,
    stats:{pool:{},compilation:{},charged:"23",retired:"19",tier2Retired:"3",precompiledRetired:"2"},threads:[{usage:{reuse:[usage,usage]}}],
    events:[hit,hit,{...hit,slot:1}]});
  assert.equal(report.tier1Retired,"14");
  assert.equal(report.tier2Retired,"3");
  assert.equal(report.nonJit,"4");
  assert.equal(report.tier1.hits,3);
  assert.equal(report.tier1.distinct,2);
  assert.equal(report.tier1.compileMs,3);
  assert.equal(report.tier1.used,1);
  assert.equal(report.tier1.firstResponseMs,18);
  assert.equal(report.tier1.firstInstallMs,21);
  assert.equal(report.tier1.firstUseMs,24);
  assert.equal(report.tier1.unusedRestoredBytes,8);
  assert.equal(report.tier1.unusedTrainedBytes,8);
  assert.equal(report.tier2.firstUseMs,undefined);
});
