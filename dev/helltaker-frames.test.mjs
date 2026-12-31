// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import {mkdirSync,mkdtempSync,readFileSync,rmSync,writeFileSync} from "node:fs";
import {join} from "node:path";
import {tmpdir} from "node:os";
import {test} from "node:test";
import {runInNewContext} from "node:vm";
import {installPuzzleKeys,measurementOptions,movementTimes,openingScene,puzzlePosition} from "./helltaker-frames.mjs";
import {launchOrder,parseEngine,prepareEngine,profileCompiler,graphPolicy,promotionPolicy,replayWorker} from "./bench-cpu.mjs";
import {summarizeRounds} from "./bench-helltaker.mjs";

test("changing a game renderer, audio DLL, or the packaged desktop invalidates the benchmark identity",t=>{
  const dir=mkdtempSync(join(tmpdir(),"execute-bench-"));
  t.after(()=>rmSync(dir,{recursive:true,force:true}));
  mkdirSync(join(dir,"assets"));
  mkdirSync(join(dir,"tests"));
  const identity=()=>prepareEngine("test=full="+dir).config.sha256;
  let hash=identity();
  for (const path of ["assets/d3d9-broker.js","assets/i386-d3d9.dll","assets/i386-openal32.dll",
      "tests/graphics-target.html","tests/windows-apps.html"]) {
    writeFileSync(join(dir,path),"A");
    assert.notEqual(identity(),hash,path);
    hash=identity();
    writeFileSync(join(dir,path),"B");
    assert.notEqual(identity(),hash,path);
    hash=identity();
    assert.equal(identity(),hash);
    const desktop=prepareEngine("test=desktop="+dir);
    assert.equal(desktop.config.sha256,hash);
    assert.equal(desktop.override.size,0);
  }
});

test("puzzle input uses presentation time and keeps verification distinct from the next frame",()=>{
  let now=15;
  const handlers={},window={gameFrames:[10],addEventListener:(name,cb,capture)=>{
    assert.equal(capture,true);
    handlers[name]=cb;
  }};
  runInNewContext("("+installPuzzleKeys+")()",{window,performance:{now:()=>now}});
  handlers.keydown({code:"Enter"});
  handlers.keydown({code:"ArrowLeft",repeat:true});
  for (const code of ["ArrowLeft","ArrowDown"]) {
    handlers.keydown({code});
    window.gameFrames.push(now+3,now+8);
    now+=10;
    handlers.keyup({code});
    window.gameFrames.push(now+6);
    now+=10;
  }
  const result={boardFrame:1,leftFrame:4,downFrame:7};
  const {puzzleKeys:keys,gameFrames:frames}=window;
  assert.equal(keys.length,4);
  assert.deepEqual(movementTimes(result,keys,frames),{
    leftInputMs:15,leftInputFrame:1,leftReleaseMs:25,leftReleaseFrame:3,leftNextFrameMs:18,
    downInputMs:35,downInputFrame:4,downReleaseMs:45,downReleaseFrame:6,downNextFrameMs:38,
  });
  assert.throws(()=>movementTimes(result,keys.slice(1),frames),/ArrowLeft/);
  assert.throws(()=>movementTimes({...result,leftFrame:5},keys,frames),/ArrowDown/);
  assert.throws(()=>movementTimes(result,keys,frames.slice(1)),/ArrowLeft/);
});

test("call comparisons change only the private call setting under automatic promotion",t=>{
  const dir=mkdtempSync(join(tmpdir(),"execute-calls-"));
  t.after(()=>rmSync(dir,{recursive:true,force:true}));
  const files=join(dir,"assets");
  mkdirSync(files);
  const original="const jit = { pages, baseline, };";
  writeFileSync(join(files,"process-worker.js"),original);
  writeFileSync(join(files,"server-worker.js"),"const pulmuManifest = {};");
  writeFileSync(join(files,"run.js"),"options.jit?.directCalls");
  const base=prepareEngine("a=auto="+dir);
  const hashes=new Set([base.config.sha256]);
  for(const policy of ["call","return","values","live","flags","simd","x87","hold","stack","pages","budget","exit","adaptive","lazy","cold","words","reals","inline","bounds","slots","sparse"]) {
    const mode="auto-"+policy;
    const {override,config}=prepareEngine("b="+mode+"="+dir);
    assert.equal(promotionPolicy(mode),"auto");
    assert.equal(config.mode,mode);
    assert.equal(config.autoSha256,base.config.sha256);
    assert(!hashes.has(config.sha256));
    hashes.add(config.sha256);
    assert.deepEqual(override.get("server-worker.js"),base.override.get("server-worker.js"));
    assert.equal(override.get("process-worker.js").toString()
      .replace(" directCalls:"+JSON.stringify(policy)+",",""),original);
    assert.equal(override.size,base.override.size+1);
  }
  assert.equal(readFileSync(join(files,"process-worker.js"),"utf8"),original);
  assert.throws(()=>prepareEngine("e=auto-share="+dir),/shared direct-call/);
  writeFileSync(join(files,"run.js"),"options.jit?.directCalls; options.jit?.shareCallers");
  const plain=prepareEngine("d=auto-values="+dir),shared=prepareEngine("e=auto-share="+dir);
  assert.equal(promotionPolicy("auto-share"),"auto");
  const live=prepareEngine("l=auto-live-share="+dir);
  assert.equal(live.config.autoSha256,plain.config.autoSha256);
  assert.notEqual(live.config.sha256,shared.config.sha256);
  assert.equal(live.override.get("process-worker.js").toString().replace(' directCalls:"live", shareCallers:true,',""),original);
  assert.equal(shared.config.autoSha256,plain.config.autoSha256);
  assert.notEqual(shared.config.sha256,plain.config.sha256);
  assert.equal(shared.override.get("process-worker.js").toString().replace(" shareCallers:true,",""),
    plain.override.get("process-worker.js").toString());
  assert.throws(()=>prepareEngine("p=auto-priced-call="+dir),/admission/);
  writeFileSync(join(files,"run.js"),"options.jit?.directCalls; options.jit?.shareCallers; options.jit?.priceCalls");
  const control=prepareEngine("a=auto="+dir);
  for (const [mode,value] of [["auto-priced-call","call"],["auto-priced-return","return"],
    ["auto-priced-return-share","return"]]) {
    const result=prepareEngine("p="+mode+"="+dir);
    const shared=mode.endsWith("-share");
    const setting=" directCalls:"+JSON.stringify(value)+", priceCalls:true,"+(shared?" shareCallers:true,":"");
    assert.equal(result.override.get("process-worker.js").toString(),original.replace("const jit = {","const jit = {"+setting));
    assert.equal(result.config.autoSha256,control.config.sha256);
    assert.equal(promotionPolicy(mode),"auto");
  }
  assert.throws(()=>prepareEngine("i=auto-indirect-share="+dir),/indirect/);
  writeFileSync(join(files,"run.js"),"options.jit?.directCalls; options.jit?.shareCallers; options.jit?.indirectCalls");
  const guarded=prepareEngine("i=auto-indirect-share="+dir);
  const same=prepareEngine("e=auto-adaptive-share="+dir);
  assert.equal(guarded.config.autoSha256,same.config.autoSha256);
  assert.notEqual(guarded.config.sha256,same.config.sha256);
  assert.equal(promotionPolicy("auto-indirect-share"),"auto");
  const noGraph=prepareEngine("i=auto-indirect-share-no-cfg="+dir);
  assert.equal(noGraph.config.sha256,guarded.config.sha256);
  assert.equal(graphPolicy(noGraph.config.mode),false);
  assert.equal(graphPolicy(guarded.config.mode),undefined);
  assert.equal(promotionPolicy(noGraph.config.mode),"auto");
  assert.equal(graphPolicy("cfg"),true);
  assert.equal(promotionPolicy("cfg"),false);
  assert.equal(graphPolicy("auto-no-cfg"),false);
  assert.equal(guarded.override.get("process-worker.js").toString().replace(" indirectCalls:true,",""),
    same.override.get("process-worker.js").toString());
  writeFileSync(join(files,"run.js"),"");
  assert.throws(()=>prepareEngine("b=auto-call="+dir),/direct-call/);
});

test("application comparisons separate the model under test from automatic promotion",()=>{
  for (const mode of ["tier0","worker","module","sync","aot"])
    assert.equal(promotionPolicy(mode),false,mode);
  for (const mode of ["promote","full","profile","profile-aot"])
    assert.equal(promotionPolicy(mode),true,mode);
  assert.equal(promotionPolicy("loop"),"loop");
  assert.equal(promotionPolicy("paths"),"paths");
  assert.equal(promotionPolicy("auto"),"auto");
  assert.equal(promotionPolicy("desktop"),undefined);
  assert.equal(parseEngine("pack=desktop@2=build").maxWorkers,2);
  assert.equal(parseEngine("traces=paths@2=build").maxWorkers,2);
});

test("only a background Pulmu compiler accepts a positive worker cap",()=>{
  assert.deepEqual(parseEngine("two=worker@2=a=b"),{label:"two",mode:"worker",maxWorkers:2,path:"a=b"});
  assert.equal(parseEngine("automatic=promote=build").maxWorkers,undefined);
  assert.equal(parseEngine("ref=tier0=build").mode,"tier0");
  assert.equal(parseEngine("calls=loop@2=build").maxWorkers,2);
  assert.equal(parseEngine("history=profile=build").mode,"profile");
  assert.equal(parseEngine("packs=profile-aot@2=build").maxWorkers,2);
  for (const mode of ["invalid@1","sync@1","tier0@1","module@1","worker@-1","worker@0","promote@2.5","full@9007199254740992"])
    assert.throws(()=>parseEngine("bad="+mode+"=build"));
});

test("the AOT replay requires a pack matching the embedded compiler",()=>{
  const worker=(pages,suffix="")=>Buffer.from("const pulmuManifest = "+JSON.stringify({pages})+";\n"+suffix);
  const routes={application:[["key",1]]};
  const valid=worker(routes);
  assert.equal(replayWorker(valid),valid);
  for (const input of [worker(),worker({application:[]}),worker(routes,"delete pulmuManifest.pages;")])
    assert.throws(()=>replayWorker(input),/requires an enabled/);
});

test("the profile compiler preserves live hints without reading or writing persistent code",async()=>{
  const source=readFileSync(new URL("../pulmu/runtime/js/compiler-worker.js",import.meta.url),"utf8");
  assert.throws(()=>profileCompiler(""),/Runtime lacks/);
  const events=[];
  const send=runInNewContext(profileCompiler(source)+"\nonmessage",{
    createPulmuPageCache(){return {};},
    createPulmuOptimizer:()=>({hints,disk})=>{
      events.push(["compile",...hints,disk]);
      return {starts:[0],wasm:new Uint8Array(1)};
    },
    resolvePulmuInput(){return {resolved:true};},
    restorePulmuPage(){events.push("read");},
    storePulmuPage(){events.push("write");},
    postMessage:message=>events.push(structuredClone(message)),
    pulmuBuild:"test",
  });
  await send({data:{kind:"pulmuInit"}});
  await send({data:{id:1,disk:["image",0],hints:[9,31]}});
  assert.deepEqual(events,[
    ["compile",9,31,undefined],
    {id:1,resolved:true,starts:[0]},
  ]);
});

test("comparison rounds balance positions and adjacent pairs across even and odd engine counts",()=>{
  for (let n=2;n<=7;++n) {
    const labels=Array.from({length:n},(_,i)=>i), copies=n%2 ? 2 : 1;
    const positions=new Uint8Array(n*n),pairs=new Uint8Array(n*n);
    for (let i=0;i<n*copies;++i) {
      const order=launchOrder(labels,i);
      assert.deepEqual(order.toSorted((a,b)=>a-b),labels);
      for (let j=0;j<n;++j) {
        ++positions[order[j]*n+j];
        if (j) ++pairs[order[j-1]*n+order[j]];
      }
    }
    assert(positions.every(v=>v===copies));
    assert(pairs.every((v,i)=>v===(i%(n+1)===0 ? 0 : copies)));
  }
});

test("puzzle comparisons pair each launch with its own reference and require verified moves",()=>{
  function row(boardMs,run=1) {
    return {run,windowMs:1,firstFrameMs:2,promptMs:3,dialogueMs:4,boardMs,leftMs:boardMs+1,downMs:boardMs+2,
      perSecond:23,medianGapMs:41,p95GapMs:61};
  }
  const rounds=[[10,20],[20,21],[50,45]].map(([a,b])=>({a:[row(a),row(17,2)],b:[row(b),row(14,2)]}));
  const [[,cold],[,warm]]=summarizeRounds(["a","b"],rounds,2);
  assert.equal(cold.pairedRatio,1.05);
  assert.equal(cold.pairedMs,1);
  assert.equal(cold.wins,1);
  assert.equal(warm.pairedMs,-3);
  assert.equal(warm.wins,3);
  assert.equal(warm.rounds,3);
  delete rounds[1].a[0].downMs;
  assert.throws(()=>summarizeRounds(["a","b"],rounds,2),/Incomplete/);
});

test("the first-frame and interactive Helltaker measurements have distinct stop conditions",()=>{
  assert.deepEqual(measurementOptions({"first-frame":true}),{repeat:1,durationMs:0});
  assert.deepEqual(measurementOptions({repeat:"2",measure:"2.5"}),{repeat:2,durationMs:2500});
  assert.throws(()=>measurementOptions({puzzle:true,"first-frame":true}),/requires/);
  for (const options of [{},{"first-frame":true,measure:"3"},{measure:"-1"},{measure:"Infinity"},
      {measure:"1",port:"4141"},{measure:"1",out:""},{measure:"3",repeat:"1.2"},{measure:"3",repeat:"0"}])
    assert.throws(()=>measurementOptions(options));
});

test("the first puzzle requires the visible tiles and checks where the player moved",()=>{
  const width=300,height=200;
  const pixels=new Uint8ClampedArray(width*height*4);
  const position=()=>puzzlePosition(pixels,width,height);
  for (const [x,y,where] of [[185,49,"start"],[168,49,"left"],[168,67,"down"]]) {
    const dot=(cx,cy,size,color)=>{
      for(let j=cy-size;j<cy+size;++j) for(let i=cx-size;i<cx+size;++i)
        pixels.set(color,(j*width+i)*4);
    };
    pixels.fill(0);
    dot(x,y,3,[231,171,156]);
    dot(150,182,5,[255,255,255]);
    assert.equal(position(),undefined);
    dot(142,79,6,[255,255,255]);
    assert.equal(position(),where);
  }
});

test("the intro, Enter prompt and portrait are distinct even when the frame count changes",()=>{
  const width=200,height=100;
  const pixels=new Uint8ClampedArray(width*height*4);
  const scene=()=>openingScene(pixels,width,height);
  const box=(x,y,w,h,r,g,b)=>{
    for (let j=y;j<y+h;++j) for (let i=x;i<x+w;++i)
      pixels.set([r,g,b,255],(j*width+i)*4);
  };
  assert.equal(scene(),undefined);
  box(60,70,72,1,255,255,255);
  assert.equal(scene(),undefined);
  box(98,82,4,2,255,40,40);
  assert.equal(scene(),"prompt");
  box(70,66,60,1,255,40,40);
  assert.equal(scene(),undefined);
  box(70,0,60,25,190,190,190);
  assert.equal(scene(),"dialogue");
});
