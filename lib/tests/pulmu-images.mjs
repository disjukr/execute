// SPDX-License-Identifier: GPL-2.0-or-later
import assert from "node:assert/strict";
import { resolve } from "node:path";
import test from "node:test";
import { linkedExports } from "../process/builtins-pe.js";
import { analyzePulmuLibrary } from "../pulmu/images.js";
import { createPulmuVerifier, verifyPulmuData } from "../pulmu/verify.js";
import { pulmuCallPairs } from "../pulmu/link.js";
import { pulmuRegions, pulmuSourceKey, trainPulmu, trainPulmuEntry } from "../pulmu/training.js";
import { compilePulmu } from "../pulmu/compile.js";
import { compile, compiler, hex, oracleModule } from "./pulmu-harness.mjs";

// Two sections, an export alias, a hole, an ordinal, a forwarder,
// a data export and a private leaf only reachable by a backwards call.
function linked() {
  const file = Buffer.alloc(0x1400);
  const nt = 64, opt = nt+24, text = opt+240, data = text+40;
  const put = (pos,...words) => words.forEach((v,i) => file.writeUInt32LE(v,pos+4*i));
  put(0,0x5a4d);
  put(60,nt);
  put(nt,0x4550,0x28664);
  put(nt+20,240,0x20b);
  put(opt+16,0x1130);
  put(opt+112,0x2000,0x90);
  put(opt+136,0x2100,24);
  put(text+8,0x1200,0x1000,0x1000,0x200);
  put(text+36,0x60000020);
  put(data+8,0x200,0x2000,0x200,0x1200);
  put(data+36,0x40000040);
  put(0x1210,10,5,2,0x2030,0x2050,0x2060);
  put(0x1230,0x1110,0,0x1120,0x2070,0x2180);
  put(0x1250,0x2078,0x2080);
  file.write("lib.foo\0strlen\0\0alias\0",0x1270);
  put(0x1300,0x1110,0x1115,0, 0x1140,0x1142,0);
  hex("31c0 c3").copy(file,0x300);
  hex("e8ebffffff").copy(file,0x310);
  hex("c3").copy(file,0x320);
  hex("cc").copy(file,0x330);
  hex("ffd0 c3").copy(file,0x340);
  return file;
}

test("AOT verification compares executed prefixes and detects a wrong result behind a valid guard", () => {
  const verify = createPulmuVerifier(oracleModule);
  const fn = {rva:0x1180, names:["sample"], abi:[{parameters:["ptr"]}]};
  const source = hex("b82a000000 8901 c3");
  const {wasm} = compile(source,0,{tier:"aot"});
  assert.equal(verify(fn,source,wasm),3);
  const wrong = Buffer.from(wasm);
  const at = wrong.lastIndexOf(hex("422a")); // i64.const 42
  assert.ok(at >= 0);
  wrong[at+1]++;
  assert.throws(() => verify(fn,source,wrong),/registers\+/);
  const indirect = hex("ff2500400000");
  assert.equal(verify(fn,indirect,compile(indirect).wasm),0);
});

test("the AOT oracle checks GS-relative TEB loads and stores on both Win64 pages", () => {
  const verify = createPulmuVerifier(oracleModule);
  const fn = {rva:0x1180,names:[],abi:[]};
  for (const op of ["8b4068","894868","488b4060","8b8050120000","c740682a000000","c780501200002a000000"]) {
    const code = hex("65488b042530000000 "+op+" c3");
    const {wasm} = compile(code,0,{tier:"aot"});
    const observed = {};
    assert.equal(verify(fn,code,wasm,undefined,observed),3);
    assert.deepEqual(observed.steps,[3,0,3]);
    if (!op.startsWith("c7")) continue;
    const wrong = Buffer.from(wasm);
    const at = wrong.lastIndexOf(hex("422a"));
    assert.ok(at >= 0);
    wrong[at+1]++;
    assert.throws(() => verify(fn,code,wrong),/TEB data/);
    assert.equal(verify(fn,code,wasm),3);
  }
});

test("a fresh AOT oracle can exercise a DLL global without leaking mappings or permissions", () => {
  const file = linked(), {dataPage} = linkedExports(file);
  const section = 64+24+240+40;
  file.writeUInt32LE(0x1000,section-40+8); // No virtual overlap with .data
  const fn = {rva:0x1180, names:[], abi:[]};
  const verify = createPulmuVerifier(oracleModule);
  function entry(source) {
    return {fn,source,dataPage,body:compile(source,0,{tier:"aot"})};
  }
  const load = entry(hex("8b05 fa0f0000 c3")); // [image+2180]
  const store = entry(hex("c705 f60f0000 2a000000 c3"));
  const thunk = entry(hex("ff25 fa0f0000"));
  file.writeBigUInt64LE(0x140002000n,0x1380);
  assert.equal(verify(fn,load.source,load.body.wasm),0);
  assert.equal(verifyPulmuData(oracleModule,load),2);
  assert.equal(verifyPulmuData(oracleModule,thunk),1);
  assert.equal(verifyPulmuData(oracleModule,store),0);
  assert.equal(dataPage(0x1180),undefined);
  assert.equal(dataPage(0x2200),undefined);
  file.writeUInt32LE(0xc0000040,section+36);
  file.writeUInt32LE(0x2000,section+8);
  assert.deepEqual(dataPage(0x3100),{bytes:Buffer.alloc(4096),writable:true});
  assert.equal(verifyPulmuData(oracleModule,store),2);
  assert.equal(file.readBigUInt64LE(0x1380),0x140002000n);
  assert.equal(verify(fn,load.source,load.body.wasm),0);
  const wrong = Buffer.from(store.body.wasm);
  const at = wrong.lastIndexOf(hex("422a"));
  assert.ok(at >= 0);
  wrong[at+1]++;
  assert.throws(() => verifyPulmuData(oracleModule,{...store,body:{wasm:wrong}}),/image data/);
});

test("the AOT verifier probes the second executable page of a standalone entry", () => {
  const verify = createPulmuVerifier(oracleModule);
  const source = hex("480fc8 480fc9 4839c8 19c0 83d8ff c3");
  for (let split=1;split<source.length;++split) {
    const rva = 0x3000-split, fn = {rva,names:[],abi:[]};
    const {wasm} = compilePulmu(compiler,source,0,{tier:"aot",rva});
    assert.equal(verify(fn,source,wasm),6);
    const stale = Buffer.from(source);
    stale[split] ^= 1;
    assert.throws(() => verify(fn,stale,wasm),/stale|budget|cold/);
  }
});

test("packaged direct calls guard the relocated callee and validate its full return across pages", () => {
  const verify = createPulmuVerifier(oracleModule);
  for (const [origin,destination] of [[0x1110,0x1100],[0x1110,0x4000],[0x1110,0x7fff1000],
    [0x1fff,0x3fff],[0x2ff9,0x1fff],[0x2ffb,0x3ffe]]) {
    const entries = [];
    analyzePulmuLibrary({name:"sample.dll",file:linked()},compiler,{
      visit(fn,body,source) { entries.push({fn,body,source}); },
    });
    const caller = entries.find(e => e.fn.rva === 0x1110);
    const leaf = entries.find(e => e.fn.rva === 0x1100);
    caller.fn.rva = caller.fn.calls[0][0] = origin;
    caller.source.writeInt32LE(destination-origin-5,1);
    caller.fn.calls[0][1] = leaf.fn.rva = destination;
    const links = [...pulmuCallPairs(compiler,entries)];
    assert.equal(links.length,1);
    const [{wasm,callee}] = links;
    assert.equal(callee,leaf);
    assert.deepEqual(WebAssembly.Module.imports(new WebAssembly.Module(wasm)).map(i=>i.name),["memory","page"]);
    assert.equal(verify(caller.fn,caller.source,wasm,callee),3);
    const stale = {...callee,source:hex("31d2 c3")};
    // A stale first part rejects the call even before probing a cold second one.
    assert.throws(() => verify(caller.fn,caller.source,wasm,stale),/stale|budget|cold code page/);
    leaf.source = hex("4885c9 7404 4889c8 c3 31c0 c3");
    Object.assign(leaf.fn,{blocks:3,span:leaf.source.length,returns:2,instructions:6});
    const [branch] = [...pulmuCallPairs(compiler,entries)];
    assert.ok(branch.branching);
    const observed = {};
    assert.equal(verify(caller.fn,caller.source,branch.wasm,leaf,observed),5);
    assert.equal(observed.returned,5);
    caller.rest = hex("48ffc0 c3 cc");
    const [{resume}] = [...pulmuCallPairs(compiler,entries)];
    assert.equal(resume.source.length,caller.fn.span+4);
    const advanced = {};
    assert.equal(verify(caller.fn,resume.source,resume.wasm,leaf,advanced),7);
    assert.equal(advanced.steps[0],observed.returns[0]+2);
    assert.equal(advanced.steps[1],observed.steps[1]); // Cold stack
    caller.rest = hex("cc");
    assert.equal([...pulmuCallPairs(compiler,entries)][0].resume,undefined);
    caller.source[1] ^= 1;
    assert.deepEqual([...pulmuCallPairs(compiler,entries)],[]);
    caller.source[1] ^= 1;
    leaf.fn.returns = 0;
    assert.deepEqual([...pulmuCallPairs(compiler,entries)],[]);
  }
});

test("a trained AOT fallthrough can override ABI samples without discarding other paths", () => {
  const source = hex("85c9 7407 b801000000 eb05 b802000000 83c003 c3");
  const name = "math.dll", fn = {rva:0x2000,names:["check"],blocks:4,abi:[]};
  const body = compile(source,0,{tier:"aot"});
  const id = pulmuSourceKey(name,fn.rva,source);
  const verify = createPulmuVerifier(oracleModule);
  const train = (n) => trainPulmuEntry(compiler,name,{source,fn,body},verify,new Map([[id,n]]));
  assert.equal(train(6),undefined);
  const {product,trained,fallthroughs} = train(5);
  assert.ok(trained && fallthroughs === 1);
  assert.equal(verify(fn,source,product.wasm),6);
  assert.equal(trainPulmuEntry(compiler,name,{source,fn,body:{...body,inline:true}},verify,new Map([[id,5]])),undefined);
});

test("an interior entry also checks nonvolatile pointers and scaled array indices", () => {
  const verify = createPulmuVerifier(oracleModule);
  const fn = {rva:0x1180,names:[],abi:[]};
  for (const source of [hex("8b4320 85c0 c3"),hex("448b0490 4585c0 c3"),hex("8b0c07 3b0c03 c3")]) {
    const {wasm} = compile(source,0,{tier:"aot"});
    assert.equal(verify(fn,source,wasm),0);
    assert.equal(verify({...fn,interior:{owner:0x1100}},source,wasm),3);
  }
});

test("hot interior entries require the same complete unwind range across builds", async () => {
  const file = linked();
  file.writeUInt32LE(0x1149,0x1310);
  hex("ffd0 31c0 83c02a c3 cc").copy(file,0x340);
  const analyze = regions => analyzePulmuLibrary({name:"math.dll",file},compiler,{regions});
  const image = analyze(), owner = image.functions.find(fn => fn.rva === 0x1140);
  const row = {training:{hot:true,key:image.key},rva:0x1142,calls:"90",retired:"280",traced:"10",tier:"tier2"};
  const train = (report,rows) => trainPulmu({manifest:{images:{},files:[]},images:[report]},undefined,rows);
  const profile = await train(image,[row,row,{...row,training:{hot:true,key:"other"}},{...row,rva:0x1140},
    {...row,rva:0x1149},{...row,retired:"10"},{...row,training:{key:image.key}}]);
  const site = {offset:2,calls:180,retired:540};
  assert.deepEqual(profile,{version:1,layouts:{},regions:{[owner.functionKey]:[site]}});
  const regions = pulmuRegions(profile);
  file.writeUInt32LE(123,64+8); // new link timestamp
  const trained = analyze(regions);
  const hot = trained.functions.find(fn => fn.interior);
  assert.equal(hot.rva,0x1142);
  assert.equal(hot.end,0x1149);
  assert.equal(hot.span,6);
  assert.deepEqual(hot.interior,{owner:owner.rva,...site});
  const fresh = {...row,training:{...row.training,key:trained.key}};
  assert.deepEqual(await train(trained,[fresh,fresh]),profile);
  file[0x348] ^= 1; // a byte outside the hot prefix still invalidates the region
  assert.ok(!analyze(regions).functions.some(fn => fn.interior));
  for (const entries of [[],[site,site],[{...site,offset:0}],[{...site,calls:-1}],[{...site,retired:1.2}]])
    assert.throws(() => pulmuRegions({version:1,regions:{[owner.functionKey]:entries}}),/Invalid/);
});

test("linked image analysis separates code, forwarders and data and follows direct calls", () => {
  const file = linked(), pe = linkedExports(file);
  assert.equal(pe.code(0x1ffe).length,2);
  assert.equal(pe.code(0x2000),undefined);
  assert.equal(pe.code(0x2200),undefined);
  assert.equal([...pe.codeExports(new Set(["alias"]))][0].rva,0x1110);
  const visited = [];
  const report = analyzePulmuLibrary({name:"ucrtbase.dll", file}, compiler, {
    wine:resolve(import.meta.dirname,"../../vendor/wine"),
    visit(fn, product, source) {
      assert.equal(source.length,product.span);
      assert.ok(WebAssembly.validate(product.wasm));
      visited.push(fn.rva);
    },
  });
  const {counts,functions:[leaf,entry,ordinal,init,other]} = report;
  assert.deepEqual([counts.exports,counts.code,counts.forwarders,counts.data],[4,2,1,1]);
  assert.deepEqual([counts.unwind,counts.candidates,counts.translated,counts.discovered],[2,5,4,1]);
  assert.deepEqual(visited.sort(),[0x1100,0x1110,0x1120,0x1140]);
  assert.equal(leaf.returns,1);
  assert.deepEqual(entry.names,["strlen","alias"]);
  assert.deepEqual(entry.abi[0].parameters,["str"]);
  assert.deepEqual(entry.calls,[[0x1110,0x1100]]);
  assert.deepEqual(ordinal.ordinals,[12]);
  assert.equal(init.initializer,true);
  assert.equal(init.route,"unsupported");
  assert.equal(other.indirectCalls,1);
  assert.equal(other.span,2);
  file.writeUInt32LE(0,64+24+112);
  assert.deepEqual([...linkedExports(file).exports()],[]);
  file.writeUInt16LE(0x14c,68);
  assert.throws(() => analyzePulmuLibrary({name:"i386.dll",file},compiler),/AMD64/);
});
