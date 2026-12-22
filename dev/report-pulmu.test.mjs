// SPDX-License-Identifier: GPL-2.0-or-later
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import test from "node:test";

function fixture(t) {
  const root = mkdtempSync(join(tmpdir(),"pulmu-report-"));
  t.after(() => rmSync(root,{recursive:true,force:true}));
  mkdirSync(join(root,"tests"));
  return root;
}

function report(...args) {
  return JSON.parse(execFileSync(process.execPath,[join(import.meta.dirname,"report-pulmu.mjs"),"--json",...args],
    {encoding:"utf8",windowsHide:true}));
}

test("the DLL inventory distinguishes entry coverage, complete RET graphs and direct gates", t => {
  const dir = fixture(t);
  const functions = [
    {route:"packed",returns:1,calls:[],layout:{trained:true},preferred:true},
    {route:"inline",returns:1,calls:[],exits:1,interior:{owner:8}},
    {route:"packed",calls:[[0,16]],linked:{continued:{}}},
    ...["direct","thin","unexercised","unsupported"].map(route => ({route})),
  ];
  writeFileSync(join(dir,"tests/pulmu-libraries.json"),
    JSON.stringify({images:[{name:"a.dll",functions},{name:"b.dll",functions}]}));
  const {rows,total} = report("--runtime",dir);
  assert.equal(rows.length,2);
  assert.deepEqual(total,{image:"Total",entries:14,aot:6,interior:2,interiorAot:2,retOnly:2,linked:2,resumed:2,
    pgo:2,sampled:0,preferred:2,direct:2,thin:2,idle:2,unsupported:2});
  assert.equal(report("--runtime",dir,"--dll","A.DLL").total.entries,7);
});

test("worker traces count each RVA once per image and exclude dynamic traces from AOT instructions", t => {
  const path = join(fixture(t),"pulmu.json");
  const a = {image:"lib.dll",tier:"aot",rva:16,retired:"9007199254740993",calls:"25",misses:"2",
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

test("function reports combine threads, keep tiers separate and rank full-width counters before limiting", t => {
  const path = join(fixture(t),"pulmu.json");
  const a = {image:"lib.dll",tier:"tier2",rva:0xab,retired:"12",calls:"1",misses:"9007199254740992",
    traced:"2",elapsed:0.5,longest:"3",cache:"disk",skipped:"3",shortBudget:"1"};
  writeFileSync(path,JSON.stringify({entries:[{...a,tier:"tier1"},a,{...a,cache:"memory",misses:"1",longest:"12"},
    {...a,rva:0x10,retired:"40",misses:"2",elapsed:20}]}));
  const {rows,total} = report("--trace",path,"--functions","--sort","misses","--limit","1");
  assert.deepEqual(rows,[{image:"lib.dll",rva:"0xab",tier:"tier2",instances:2,disk:1,longest:"12",
    skipped:"6",shortBudget:"2",calls:"2",misses:"9007199254740993",retired:"24",aot:"0",traces:"4",workerMs:1}]);
  assert.deepEqual(total,{image:"Total",instances:4,disk:3,longest:"12",
    skipped:"12",shortBudget:"4",calls:"4",misses:"18014398509481987",retired:"76",aot:"0",traces:"8",workerMs:21.5});
  assert.equal(report("--trace",path,"--functions").rows[0].rva,"0x10");
});
