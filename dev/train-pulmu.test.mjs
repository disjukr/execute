// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import test from "node:test";
import { encodePulmuPack } from "../pulmu/tier3/pack/encode.mjs";
import { pulmuSourceKey } from "../pulmu/tier3/profile/training.mjs";
import { mergePulmuTraining } from "./pulmu-training.mjs";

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
