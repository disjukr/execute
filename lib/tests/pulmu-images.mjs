// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import { linkedExports } from "../process/builtins-pe.js";
import { analyzePulmuImage } from "../../pulmu/tier3/analysis/images.mjs";
import { createPulmuAotVerifier } from "../../pulmu/tier3/pack/verify.mjs";
import { pulmuRegions, pulmuSourceKey, pulmuTraining, trainPulmu } from "../../pulmu/tier3/profile/training.mjs";
import { Compiler, VERSIONED_LOCKS } from "../../pulmu/runtime/js/compiler.mjs";
import { base, compare, compiler as module, data, dataVA, hex, load, loadPages, mapData, regs, reset } from "./pulmu-corpus.mjs";

const compiler = new Compiler(module);
const verify = createPulmuAotVerifier(module,1n);
function build(bytes, entries, wide=true) {
  compiler.load(bytes,0n,wide);
  const wasm=compiler.compile(entries.map(BigInt),1n,
    {tier:3,paged:true,relocate:true,deopt:true,shared:VERSIONED_LOCKS});
  assert.ok(wasm && WebAssembly.validate(wasm));
  return wasm;
}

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
  put(opt+56,0x3000);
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

test("AOT verification detects incorrect register and memory results behind a valid entry", () => {
  for (const [body,kind] of [["b82a000000 8901 c3","slot"],["c701 2a000000 c3","memory"]]) {
    const bytes=Buffer.alloc(4096,0xcc);
    hex(body).copy(bytes,0x180);
    const wasm=build(bytes,[0x180]);
    assert.equal(verify(wasm,bytes,[0x180],true,body),1);
    // Substitute an equally valid translation with one different immediate.
    const changed=Buffer.from(bytes);
    changed[changed.indexOf(42,0x180)]=43;
    const wrong=build(changed,[0x180]);
    assert.throws(()=>verify(wrong,bytes,[0x180],true,body),new RegExp("AOT mismatch.*"+kind));
    assert.equal(verify(wasm,bytes,[0x180],true,body),1);
  }
});

test("AOT verification resumes x87 guards at the committed PC before a write fault or return", () => {
  // With an empty x87 stack the specialized FSTP hands back to Tier 0.
  // [ebp-4] is unmapped, [ecx] is writable in the longer execution.
  for (const wide of [false,true]) for (const store of ["d95dfc","d919"]) {
    const bytes=Buffer.alloc(4096,0xcc);
    hex("90 83c404 "+store+" c3").copy(bytes,0x180);
    const wasm=build(bytes,[0x180],wide);
    assert.equal(verify(wasm,bytes,[0x180],wide,store),1);
    // Change a committed result beyond the one-step check. Restarting
    // the whole entry instead of the uncommitted suffix would hide it.
    const changed=Buffer.from(bytes);
    changed[0x183]=8;
    const wrong=build(changed,[0x180],wide);
    assert.throws(()=>verify(wrong,bytes,[0x180],wide,store),/AOT mismatch.*23 steps.*slot 4 =/);
  }
});

test("GS-relative TEB loads and stores cover both Win64 pages", () => {
  for (const op of ["8b4068","894868","488b4060","8b8050120000","c740682a000000","c780501200002a000000"]) {
    load(hex("65488b042530000000 "+op+" c3"));
    mapData(dataVA+4096n,3);
    reset([0n,53n,0n,0n,dataVA+2048n]);
    regs[25]=dataVA;
    data.fill(0);
    data.writeBigUInt64LE(dataVA,0x30);
    data.writeBigUInt64LE(dataVA+0x340n,0x60);
    data.writeUInt32LE(61,0x68);
    data.writeUInt32LE(71,0x250);
    compare(3,3);
    if (op.startsWith("c7")) assert.equal(data.readUInt32LE(op.length>14?0x250:0x68),42);
    else if (op.startsWith("89")) assert.equal(data.readUInt32LE(0x68),53);
    else assert.equal(regs[0],op==="8b4068"?61n:op==="488b4060"?dataVA+0x340n:71n);
  }
});

test("image globals, import jumps and write permissions follow the current PE mapping", () => {
  const file=linked(), {dataPage}=linkedExports(file), section=64+24+240+40;
  file.writeUInt32LE(0x1000,section-40+8);
  file.writeBigUInt64LE(0x140002000n,0x1380);
  assert.equal(dataPage(0x1180),undefined);
  assert.equal(dataPage(0x2200),undefined);
  for (const writable of [false,true]) {
    if (writable) {
      file.writeUInt32LE(0xc0000040,section+36);
      file.writeUInt32LE(0x2000,section+8);
      assert.deepEqual(dataPage(0x3100),{bytes:Buffer.alloc(4096),writable:true});
    }
    const page=dataPage(0x2180);
    assert.equal(page.writable,writable);
    for (const [op,type] of [["8b05 fa0f0000","load"],["c705 f60f0000 2a000000","store"],["ff25 fa0f0000","jump"]]) {
      loadPages([[0x1180,hex(op+" c3")]],0x1180,base+0x2000n);
      if (!writable) mapData(base+0x2000n,1);
      page.bytes.copy(data);
      reset();
      compare(1,type==="store"&&!writable?0:1);
      if (type==="load") assert.equal(regs[0],0x40002000n);
      if (type==="jump") assert.equal(regs[16],0x140002000n);
      if (type==="store") assert.equal(data.readUInt32LE(0x180),writable?42:0x40002000);
      assert.equal(file.readBigUInt64LE(0x1380),0x140002000n);
    }
  }
});

test("a standalone AOT entry checks each split of its fetch window", () => {
  const source=hex("480fc8 480fc9 4839c8 19c0 83d8ff c3");
  for (let split=1;split<source.length;++split) {
    const at=4096-split;
    const bytes=Buffer.alloc(4110,0xcc);
    source.copy(bytes,at);
    const wasm=build(bytes,[at]);
    assert.equal(verify(wasm,bytes,[at],true,"split "+split),1);
    loadPages([[at,source]],at);
    reset([0xabba001122334455n,0x13371337n,0n,0n,dataVA]);
    data.fill(0);
    compare(6,6);
  }
});

test("relocated direct calls resume at the full return address across split pages", () => {
  for (const [origin,destination] of [[0x1110,0x1100],[0x1110,0x4000],[0x1110,0x7fff1000],
    [0x1fff,0x3fff],[0x2ff9,0x1fff],[0x2ffb,0x3ffe]]) {
    const caller=hex("e800000000 48ffc0 c3 cc");
    caller.writeInt32LE(destination-origin-5,1);
    for (const body of ["31c0 c3","4885c9 7404 4889c8 c3 31c0 c3"]) {
      loadPages([[origin,caller],[destination,hex(body)]],origin);
      for (const n of [0n,99n]) {
        data.fill(0);
        reset([33n,n,0n,0n,dataVA+0x100n]);
        compare(1,1);
        assert.equal(data.readBigUInt64LE(0xf8),base+BigInt(origin+5));
        compare(body.startsWith("31")?2:4,body.startsWith("31")?2:4);
        assert.equal(regs[16],base+BigInt(origin+5));
        compare(2,2);
        assert.equal(regs[0],body.startsWith("31")?1n:n+1n);
        assert.equal(regs[4],dataVA+0x108n);
      }
    }
  }
});

test("both arms of a profiled fallthrough and scaled interior pointers remain executable", () => {
  const bytes=Buffer.alloc(4096,0xcc);
  hex("85c9 7407 b801000000 eb05 b802000000 83c003 c3").copy(bytes);
  const entries=[0,4,11,16];
  assert.equal(verify(build(bytes,entries),bytes,entries,true,"branches"),entries.length);
  load(bytes);
  for (const n of [0n,1n]) {
    reset([0n,n,0n,0n,dataVA]);
    data.fill(0);
    compare(n?6:5,n?6:5);
    assert.equal(regs[0],n?4n:5n);
  }
  for (const op of ["8b4320 85c0 c3","448b0490 4585c0 c3","8b0c07 3b0c03 c3"]) {
    load(hex(op));
    reset([op.startsWith("8b0c")?16n:dataVA,0n,4n,dataVA,dataVA+0x100n,0n,0n,dataVA]);
    data.fill(0);
    data.writeUInt32LE(53,16);
    data.writeUInt32LE(59,32);
    compare(3,3);
    assert.equal(op.startsWith("44")?regs[8]:op.startsWith("8b0c")?regs[1]:regs[0],op.startsWith("8b43")?59n:53n);
  }
});

test("hot interior entries require the same complete unwind range across builds", async () => {
  const file = linked();
  file.writeUInt32LE(0x1149,0x1310);
  hex("ffd0 31c0 83c02a c3 cc").copy(file,0x340);
  const analyze = regions => analyzePulmuImage(compiler,{name:"math.dll",file},{regions});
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
  assert.notEqual(trained.key,image.key);
  assert.equal(trained.stats.trained,1);
  assert.equal(trained.pages[0].entries[0],0x142);
  assert.equal(trained.pages[0].weights.get(0x142),540);
  const fresh = {...row,training:{...row.training,key:trained.key}};
  assert.deepEqual(await train(trained,[fresh,fresh]),profile);
  file[0x348] ^= 1; // a byte outside the hot prefix still invalidates the region
  assert.equal(analyze(regions).stats.trained,0);
  for (const entries of [[],[site,site],[{...site,offset:0}],[{...site,calls:-1}],[{...site,retired:1.2}]])
    assert.throws(() => pulmuRegions({version:1,regions:{[owner.functionKey]:entries}}),/Invalid/);
});

test("page preferences and validated layout call counts reach the DLL planner", () => {
  const file=linked(), name="math.dll";
  const analyze = profile => analyzePulmuImage(compiler,{name,file},profile);
  const page=analyze().pages[0];
  const first=pulmuSourceKey(name,page.base,page.bytes);
  const id=pulmuSourceKey(name,0x1140,linkedExports(file).code(0x1140,
    analyze().functions.find(fn=>fn.rva===0x1140).end));
  const profile=pulmuTraining({version:1,preferred:[first],layouts:{[id]:{length:2,calls:101,votes:80}}});
  const trained=analyze(profile).pages[0];
  assert.equal(trained.preferredSource,first);
  assert.equal(trained.weights.get(0x140),101);
  assert.equal(trained.entries[0],0x140);
  file[0x348]^=1;
  assert.equal(analyze(profile).pages[0].preferredSource,undefined);
});

test("linked image analysis separates code, forwarders and data and follows direct calls", () => {
  const file = linked(), pe = linkedExports(file);
  assert.equal(pe.code(0x1ffe).length,2);
  assert.equal(pe.code(0x2000),undefined);
  assert.equal(pe.code(0x2200),undefined);
  assert.equal([...pe.codeExports(new Set(["alias"]))][0].rva,0x1110);
  const rows=[...pe.exports()];
  assert.deepEqual([rows.length,[...pe.codeExports()].length,rows.filter(r=>r.forward).length,
    rows.filter(r=>!r.forward&&!pe.code(r.rva)).length],[4,2,1,1]);
  assert.equal(rows.find(r=>r.rva===0x1120).ordinal,12);
  const report=analyzePulmuImage(compiler,{name:"ucrtbase.dll",file});
  const {stats,functions,pages:[page]}=report;
  assert.deepEqual([stats.exports,stats.unwind,stats.seeds,stats.pages],[2,2,4,1]);
  assert.deepEqual(functions.map(fn=>fn.rva),[0x1110,0x1120,0x1130,0x1140]);
  assert.deepEqual(functions[0].names,["strlen","alias"]);
  assert.ok(functions[2].initializer);
  assert.equal(functions[3].end,0x1142);
  assert.ok(page.starts.has(0x100),"the private backwards callee was discovered");
  const offsets=[...page.starts];
  assert.equal(verify(build(page.bytes,offsets),page.bytes,offsets,true,"linked"),offsets.length);
  file.writeUInt32LE(0,64+24+112);
  assert.deepEqual([...linkedExports(file).exports()],[]);
  file.writeUInt16LE(0x14c,68);
  file.writeUInt16LE(0x10b,64+24);
  const pe32=analyzePulmuImage(compiler,{name:"i386.dll",file});
  assert.equal(pe32.longMode,false);
  assert.equal(pe32.stats.unwind,0);
  assert.equal(pe32.pages[0].longMode,false);
});
