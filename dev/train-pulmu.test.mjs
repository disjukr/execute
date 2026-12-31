// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import test from "node:test";
import { encodePulmuPack } from "../pulmu/tier3/pack/encode.mjs";
import { pulmuSourceKey, trainPulmu } from "../pulmu/tier3/profile/training.mjs";
import { acceptedPulmuTraining, mergePulmuTraining } from "./pulmu-training.mjs";
import { pulmuPageKey } from "../pulmu/runtime/memory/page-key.mjs";

const name = "sample.dll", key = "test", source = Buffer.from([0x31,0xc0,0xc3]);
const id = pulmuSourceKey(name,16,source), owner = "1".repeat(64);
const input = (session,calls,balance) => ({session,entries:[
  {image:"private.exe",cache:"pack",rva:16,calls,training:{key,length:2,balance}},
  {rva:18,calls,retired:calls*3,training:{key,hot:true}},
]});

function sample(t) {
  const root = mkdtempSync(join(tmpdir(),"pulmu-training-"));
  t.after(() => rmSync(root,{recursive:true,force:true}));
  const write = (file,value) => writeFileSync(join(root,file),JSON.stringify(value));
  mkdirSync(join(root,"tests"));
  mkdirSync(join(root,"assets"));
  const fn = {rva:16,end:19,span:3,preferred:true,route:"packed",functionKey:owner,layout:{length:2,trained:true}};
  const interior = {rva:18,end:19,span:1,preferred:true,route:"packed",interior:{owner:16,offset:2}};
  const entries = [fn,interior].map(fn => ({fn,source:source.subarray(fn.rva-16),body:{wasm:Buffer.alloc(1)}}));
  const {data,digest,size,ranges:[{start,end,first,count}]} = encodePulmuPack([{key,entries}]);
  writeFileSync(join(root,"assets/test.bin"),data);
  const manifest = {files:[{name:"test.bin",digest,size}],images:{[key]:[[start,end,0,first,count]]}};
  const report = {manifest,images:[{name,key,functions:[fn,interior]}],totals:{verified:2}};
  const publish = () => write("tests/pulmu-libraries.json",report);
  publish();
  write("first",input("one",5,5));
  write("second",input("two",3,0));
  return {write,fn,publish,run(...args) {
    execFileSync(process.execPath,[join(import.meta.dirname,"train-pulmu.mjs"),"--runtime",root,"--out","output",...args],
      {cwd:root,windowsHide:true,stdio:"pipe"});
    return JSON.parse(readFileSync(join(root,"output")));
  }};
}

test("training pools votes across launches and uses only the selected DLL source and offsets", t => {
  const {write,fn,publish,run} = sample(t);
  const both = run("--trace","first","--trace","second");
  assert.deepEqual(both,{version:1,layouts:{[id]:{length:2,calls:8,votes:5}},
    regions:{[owner]:[{offset:2,calls:8,retired:24}]},preferred:[id]});
  assert.deepEqual(run("--trace","second","--trace","first"),both);
  write("candidate",both);
  assert.deepEqual(run("--verified","candidate"),both);
  fn.layout.length = 3;
  fn.functionKey = "2".repeat(64);
  publish();
  assert.deepEqual(run("--verified","candidate"),{version:1,layouts:{},preferred:[id]});
});

test("new observations can remove an old majority without discarding unrelated hints", t => {
  const {write,run} = sample(t);
  const first = run("--trace","first");
  write("base",first);
  const merged = run("--base","base","--trace","second");
  assert.deepEqual(merged,{version:1,layouts:{},regions:{[owner]:[{offset:2,calls:3,retired:9}]},preferred:[id]});
  assert.deepEqual(mergePulmuTraining(first,{version:1,layouts:{}}),first);
});

test("training rejects overlapping captures, a mismatched DLL build and invalid modes", t => {
  const {write,run} = sample(t);
  write("another",input("one",6,5));
  assert.throws(() => run("--trace","first","--trace","another"),/Duplicate trace/);
  const wrong = input("bad",3,1);
  wrong.entries[0].training.key = "other";
  write("wrong",wrong);
  assert.throws(() => run("--trace","wrong"),/DLL image differs/);
  assert.throws(() => run("--trace","first","--verified","second"),/Choose --trace/);
  assert.throws(() => run("--verified","first","--base","second"),/Choose --trace/);
});

test("DLL page observations select only a matching build, mode, name and address", async () => {
  const bytes = Buffer.alloc(4110,0xcc);
  bytes.set(source,16);
  const family="runtime", index=3;
  const {data,digest,size,ranges:[{start,end,first,count}]} = encodePulmuPack([{key:family,entries:[
    {fn:{rva:index,span:1,preferred:true},source:bytes,body:{wasm:Buffer.alloc(1)}},
  ]}]);
  const fetchAsset=()=>new Response(data);
  const pageId=pulmuSourceKey(name,4096,bytes);
  const pageKey=pulmuPageKey(bytes,true,262144n,2).key;
  const manifest={files:[{name:"test.bin",digest,size}],images:{[family]:[[start,end,0,first,count]]},
    pages:{[family]:[[pageKey,index]]}};
  const page={base:4096,family,index,entries:[16,18],missing:[]};
  const image={name,key,longMode:true,pages:[page],functions:[{rva:4112,end:4115,functionKey:owner}]};
  const report={images:[image],manifest};
  const row={pageKey,image:"C:\\Program Files\\SAMPLE.DLL",rva:4114,tier:"tier1",calls:"3",retired:"9"};
  const bad=[{image:"renamed.dll"},{pageKey:pulmuPageKey(bytes,false,262144n,2).key},
    {pageKey:"unknown"},{rva:18},{rva:-1},{calls:"0"},{retired:"0"},{cache:"host"}];
  const rejects=bad.map(delta=>({...row,...delta}));
  const train=rows=>trainPulmu(report,fetchAsset,rows);
  const empty={version:1,layouts:{}};
  assert.deepEqual(await train(rejects),empty);
  assert.deepEqual(await trainPulmu({...report,images:[image,image]},fetchAsset,[row]),empty);
  const candidate=await train([row,...rejects,row]);
  const regions={[owner]:[{offset:2,calls:6,retired:18}]};
  assert.deepEqual(candidate,{...empty,regions,preferred:[pageId]});
  const accept=()=>acceptedPulmuTraining(report,fetchAsset,candidate);
  page.preferredSource=pageId;
  assert.deepEqual(await accept(),candidate);
  page.missing=[18];
  assert.deepEqual(await accept(),{...empty,preferred:[pageId]});
  page.missing=[16,18];
  assert.deepEqual(await accept(),empty);
  Object.assign(image,{name:"i386-"+name,longMode:false});
  const mode32=pulmuPageKey(bytes,false,262144n,2).key;
  manifest.pages[family][0][0]=mode32;
  assert.deepEqual((await train([{...row,pageKey:mode32}])).preferred,[pulmuSourceKey(image.name,4096,bytes)]);
});
