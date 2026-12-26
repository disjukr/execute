// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import { createPulmuClient, pulmuRange } from "../pulmu/client.js";
import { createPulmuBroker, precompiledPulmu } from "../pulmu/broker.js";
import { createPulmuPacks } from "../pulmu/packs.js";
import { encodePulmuPack } from "../pulmu/package.js";
import { pulmuSourceKey, trainPulmu, pulmuLayouts, pulmuTraining } from "../pulmu/training.js";
import { createPulmuCompiler, pulmuGuestLoad } from "../pulmu/scheduler.js";
import { resolvePulmuInput } from "../process/pulmu-optimize.js";
import { createPulmuBaselineBroker, createPulmuBaselineClient, createPulmuNotifications } from "../process/pulmu-baseline.js";
import { createPulmuPageClient, createPulmuPageRegistry } from "../process/pulmu-pages.js";
import { createPulmuHistory } from "../process/pulmu-history.js";
import { createSharedJitCache } from "../browser/shared-jit.js";
import { preparePulmu } from "../pulmu/startup.js";
import { pulmuImageKey } from "../browser/pe.js";
import { createPulmuProfiles, pulmuHints } from "../pulmu/profile.js";
import { collectPulmu } from "./pulmu-trace.ts";
import { BaselineDemand, TransferDemand } from "../../pulmu/runtime/demand.mjs";

test("launches with the same guest PID and TID retain separate cumulative DLL counters", () => {
  const target = {}, trace = collectPulmu(target);
  function report(group, count) {
    trace({kind:"pulmuStats", group, pid:32, tid:36, final:false, retired:count, cycleRetired:0n,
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

test("baseline timings sum the latest report from each CPU without mutating snapshots", () => {
  const target={}, trace=collectPulmu(target);
  function report(tid,worker,deliveryMs) {
    trace({kind:"pulmuStats", group:1, pid:32, tid, final:false, retired:0n, cycleRetired:0n,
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
const pc = image.base + 0x10f0n;

function mapped() {
  const memory = new WebAssembly.Memory({initial:1});
  const records = new Uint32Array(memory.buffer, image.unwind, 9);
  records.set([0x1000,0x10f0,0x3000, 0x10f0,0x1140,0x3020, 0x1ff0,0x2200,0x3040]);
  return {
    memory,
    linearCode(va, size) { return this.linearRead(va, size); },
    linearRead(va, size) {
      return va < image.base || va + size > image.base + BigInt(image.size) ? 0n : va - image.base;
    },
  };
}

test("PE runtime function entries are half-open and optional", () => {
  const core = mapped();
  const find = rva => pulmuRange(core, image, rva);
  assert.equal(find(-1), null);
  assert.equal(find(image.size), null);
  assert.equal(find(0x10ef).begin, 0x1000);
  assert.equal(find(0x10f0).end, 0x1140);
  assert.equal(find(0x113f).begin, 0x10f0);
  assert.equal(find(0x1140).unwind, false);
  assert.equal(find(0x1fff).end, 0x2200);
  assert.equal(pulmuRange(core, {...image,unwindSize:35}, 0x1001).unwind, false);
  assert.equal(pulmuRange(core, {...image,unwind:0x5fff}, 0x1001).unwind, false);
  core.linearRead = () => 0n;
  assert.equal(find(0x1030).unwind, false);
});

test("selection joins independently mapped executable pages, never reading past the function", () => {
  const requests = [];
  const core = mapped();
  const bytes = new Uint8Array(core.memory.buffer);
  const client = createPulmuClient(msg => requests.push(msg));
  client.image(core, image);
  assert.equal(requests[0].kind, "pulmuImage");
  assert.equal(requests[1].reason, "entry");
  bytes[0x1ff0] = 42;
  bytes[0x3800] = 77;
  let executable = true;
  core.linearCode = (va,size) => {
    assert.ok((va & 4095n)+size <= 4096n);
    return va === image.base+0x2000n ? (executable ? 0x3800n : 0n) : core.linearRead(va,size);
  };
  client.enqueue({image, rvas:[0x1ff5,0x1ff5,0x6000], reason:"hot"});
  client.install(core);
  bytes[0x1ff0] = 43;
  assert.equal(requests.length, 4);
  assert.equal(requests[2].reason, "pdata");
  assert.equal(requests[2].bytes.length, 0x210);
  assert.equal(requests[2].bytes[0], 42);
  assert.equal(requests[2].bytes[16], 77);
  assert.equal(requests[3].offset, 5);
  assert.deepEqual(requests[3].bytes, requests[2].bytes);
  assert.equal(requests[3].pc, image.base + 0x1ff5n);
  client.enqueue({image, rvas:[0x2100,0x3100], reason:"hot"});
  client.install(core);
  assert.deepEqual(requests.slice(-2).map(r => [r.offset, r.bytes.length]), [[0x100,0x200],[0,0x1000]]);
  executable = false;
  client.enqueue({image, rvas:[0x1fff], reason:"hot"});
  client.install(core);
  assert.equal(requests.at(-1).bytes.length, 16);
  assert.equal(requests.at(-1).offset, 15);
});

test("out-of-order JIT subscribers share functions, skip departed workers and stale slots", () => {
  const workers = new Set();
  function create() {
    const messages = [];
    const w = {jitNotifications:new Int32Array(new SharedArrayBuffer(4)),
      postMessage(msg) { messages.push(msg); }, messages};
    workers.add(w);
    return w;
  }
  const a = create(), b = create(), c = create();
  const compiled = [];
  const update = createPulmuBroker(() => workers.values(), (msg, receive) =>
    msg.kind === "pulmuRead" ? receive({rvas:[]}) : compiled.push(receive));
  const jit = createSharedJitCache(() => workers.values(), () => new Promise(() => {}), update.hot);
  update(a, {kind:"pulmuImage", image});
  const block = {slot:5, generation:2n};
  jit(b, {kind:"jitRequest", ...block});
  jit(a, {kind:"jitCompile", pc, ...block});
  for (const worker of [a,b]) {
    assert.deepEqual(worker.messages.shift().rvas, [0x10f0]);
    update(worker, {kind:"pulmuCompile", pc, key:image.key, rva:0x10f0});
  }
  assert.equal(compiled.length, 1);
  workers.delete(a);
  compiled[0]({module:"compiled", span:17, prefix:9});
  assert.equal(a.messages.length, 0);
  assert.equal(b.messages.shift().module, "compiled");
  assert.equal(b.jitNotifications[0], 2);
  jit(c, {kind:"jitRequest", ...block});
  assert.equal(c.messages.shift().prefix, 9);
  const d = create();
  jit(c, {kind:"jitRetire", ...block});
  jit(d, {kind:"jitRequest", ...block});
  jit(d, {kind:"jitCompile", ...block, generation:1n, pc});
  assert.equal(d.messages.length, 0);
});

test("a late invalidation cannot evict a replacement at the same PC", () => {
  const messages = [];
  const w = {jitNotifications:new Int32Array(new SharedArrayBuffer(4)), postMessage(msg) { messages.push(msg); }};
  let versions = 0;
  const update = createPulmuBroker(() => [w], (msg, done) => {
    if (msg.kind === "pulmuCompile") done({span:4, module:++versions});
  });
  update(w, {kind:"pulmuImage", image});
  const candidate = {kind:"pulmuCompile", pc, key:image.key, rva:0x10f0};
  update(w, candidate);
  const first = messages.pop();
  update(w, {kind:"pulmuRetire", pc, version:first.version});
  update(w, candidate);
  assert.equal(messages.pop().module, 2);
  update(w, {kind:"pulmuRetire", pc, version:first.version});
  update(w, candidate);
  assert.equal(versions, 2);
  assert.equal(messages.length, 0);
});

test("learn only live translations, once per process, and replay relative to a new base", () => {
  const events = [], writes = [], compiled = [];
  const a = {jitNotifications:new Int32Array(new SharedArrayBuffer(4)), postMessage(msg) { events.push(msg); }};
  const compile = (msg, done) => {
    if (msg.kind === "pulmuRead") done({rvas:writes.map(item => item.rva)});
    if (msg.kind === "pulmuLearn") { writes.push(msg); done({stored:true}); }
    if (msg.kind === "pulmuCompile") { compiled.push(msg); done({module:"code",span:20}); }
  };
  const first = createPulmuBroker(() => [a], compile);
  first(a, {kind:"pulmuImage", image});
  first(a, {kind:"pulmuCompile", pc, key:image.key, rva:0x10f0});
  const {version} = events.pop();
  first(a, {kind:"pulmuLearn", pc, version:version-1});
  assert.equal(writes.length, 0);
  for (let i = 0; i < 3; ++i) first(a, {kind:"pulmuLearn", pc, version});
  assert.deepEqual(writes, [{kind:"pulmuLearn", key:image.key, rva:0x10f0,cycle:undefined,update:false}]);
  const relocated = {...image, base:0x180000000n};
  const next = createPulmuBroker(() => [a], compile);
  next(a, {kind:"pulmuImage", image:relocated});
  const client = createPulmuClient(msg => next(a, msg));
  const core = mapped();
  core.linearCode = (va, size) => core.linearRead(va - relocated.base + image.base, size);
  client.enqueue(events.pop());
  client.install(core);
  assert.equal(compiled.at(-1).reason, "profile");
  assert.equal(compiled.at(-1).pc, relocated.base + 0x10f0n);
});

test("unloading an image invalidates in-flight work across threads and reloads at the same base", () => {
  const jobs = [];
  function thread() {
    return {jitNotifications:new Int32Array(new SharedArrayBuffer(4)), messages:[],
      postMessage(message) { this.messages.push(message); }};
  }
  const a = thread(), b = thread();
  const update = createPulmuBroker(() => [a,b], (msg,done) => {
    if (msg.kind === "pulmuRead") done({rvas:[0x10f0]});
    else jobs.push(done);
  });
  const candidate = mapping => ({kind:"pulmuCompile", pc, key:image.key, rva:0x10f0, mapping});
  update(a, {kind:"pulmuImage", image});
  const old = a.messages.shift().image.mapping;
  update(a, candidate(old));
  update(b, {kind:"pulmuForget", base:image.base});
  for (const worker of [a,b])
    assert.deepEqual(worker.messages.shift().forget, {base:image.base, size:image.size});
  update(b, candidate(old));
  update(b, {kind:"pulmuImage", image});
  const fresh = b.messages.shift().image.mapping;
  assert.notEqual(old, fresh);
  update(a, candidate(old));
  jobs[0]({span:4,module:"late"});
  assert.equal(a.messages.length,0);
  assert.equal(jobs.length,1);
  update(b, candidate(fresh));
  jobs[1]({span:4,module:"fresh"});
  assert.equal(b.messages.shift().module,"fresh");
});

// (module (func (export "f")))
const moduleBytes = Buffer.from("0061736d0100000001040160000003020100070501016600000a040102000b","hex");
const module = new WebAssembly.Module(moduleBytes);

test("precompiled DLL entries require an exact live span and share the compiled module", async () => {
  const record = {source:[1,2,3], wasm:moduleBytes.toString("base64"), foldedLoops:0, unrolledLoops:0};
  const libraries = {test:{32:record}};
  const live = {key:"test", rva:32, offset:1, bundled:true, bytes:new Uint8Array([9,1,2,3,9])};
  const select = changes => precompiledPulmu(libraries, {...live, ...changes});
  const first = await select({});
  assert.ok(first.precompiled && first.module instanceof WebAssembly.Module);
  assert.equal(first.span,3);
  assert.equal((await select({offset:0, bytes:[1,2,3]})).module,first.module);
  for (const change of [{bundled:false},{key:"other"},{rva:33},{offset:0},{offset:1.5},{bytes:undefined},
    {bytes:[0,1,2]},{bytes:[0,8,2,3]},{bytes:[0,1,8,3]},{bytes:[0,1,2,8]}])
    assert.equal(await select(change),undefined);
  const invalid = {test:{32:{...record, module:undefined, wasm:"broken"}}};
  assert.equal(await precompiledPulmu(invalid, live),undefined);
});

const dllTable = () => ({[image.key]:{[0x10f0]:{source:[1,2,3], wasm:moduleBytes.toString("base64")}}});
const dllRequest = {kind:"pulmuCompile",key:image.key,rva:0x10f0,pc,bytes:new Uint8Array([1,2,3])};

function testPack() {
  const body = {wasm:moduleBytes};
  const entries = [0x1000,0x10f0,0x2010].map(rva => ({
    fn:{rva,span:3,preferred:rva === 0x10f0},source:dllRequest.bytes,body,foldedLoops:1,unrolledLoops:2,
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
  const id = pulmuSourceKey("math.dll",0x10f0,dllRequest.bytes);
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
  assert.equal(hints.get(pulmuSourceKey("other.dll",0x10f0,dllRequest.bytes)),undefined);
  assert.equal(hints.get(pulmuSourceKey("math.dll",0x2010,dllRequest.bytes)),undefined);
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

test("lazy DLL packs validate payload and live bytes, deduplicate and respect half-open ranges", async () => {
  const {manifest,data} = testPack();
  let fetches = 0;
  const packs = createPulmuPacks(manifest, name => {
    assert.equal(name,"test.bin");
    ++fetches;
    return new Response(data);
  });
  const live = {...dllRequest,bundled:true};
  const request = patch => precompiledPulmu({}, {...live,...patch}, packs);
  for (const patch of [{bundled:false},{key:"foreign"},{rva:0x2013},{rva:0xfff}])
    assert.equal(await request(patch),undefined);
  assert.equal(fetches,0);
  const [a,b] = await Promise.all([request({}),request({rva:0x1000})]);
  assert.ok(a.module instanceof WebAssembly.Module);
  assert.equal(a.cache,"pack");
  assert.equal(a.module,b.module);
  assert.deepEqual([a.foldedLoops,a.unrolledLoops],[1,2]);
  assert.equal((await packs.find("test",0x10f2,true)).rva,0x10f0);
  assert.equal(await packs.find("test",0x10f3,true),undefined);
  assert.equal(await request({rva:0x10f2}),undefined);
  assert.equal(await request({bytes:[1,2,0]}),undefined);
  assert.equal(fetches,1);
  const wrong = Buffer.from(data);
  wrong[8] ^= 1;
  for (const failed of [() => new Response(wrong),() => new Response(null,{status:404}),() => Promise.reject(Error("offline"))])
    assert.equal(await precompiledPulmu({},live,createPulmuPacks(manifest,failed)),undefined);
});

test("one verified index answers misses and serves preferred DLL entries without reading the other bodies", async () => {
  const entries = [0x1000,0x10f0,0x2010].map(rva => ({
    fn:{rva,span:3,preferred:rva === 0x10f0},source:dllRequest.bytes,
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
    const get = rva => precompiledPulmu({}, {...dllRequest,rva,bundled:true},packs);
    assert.equal(await get(0x1002),undefined);
    const firstUse = await get(0x10f0);
    assert.ok(firstUse.module instanceof WebAssembly.Module);
    assert.deepEqual(calls,["index"]);
    const [a,b] = await Promise.all([get(0x1000),get(0x2010)]);
    if (broken) assert.deepEqual([a,b],[undefined,undefined]);
    else {
      assert.ok(a.module instanceof WebAssembly.Module && b.module instanceof WebAssembly.Module);
      assert.notEqual(a.module,firstUse.module);
      assert.equal((await packs.find("test",0x1001,true)).rva,0x1000);
    }
    assert.equal(firstUse.module,(await get(0x10f0)).module);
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

test("a DLL pack goes through the loader and ignores a mapping retired during fetch", async () => {
  const {manifest,data} = testPack();
  for (const unmap of [false,true]) {
    const fetch = Promise.withResolvers(), hot = Promise.withResolvers(), ready = Promise.withResolvers();
    const packs = createPulmuPacks(manifest, () => fetch.promise);
    const messages = [];
    const w = {jitNotifications:new Int32Array(new SharedArrayBuffer(4)),postMessage(m) {
      messages.push(m);
      if (m.rvas) hot.resolve(m);
    }};
    const update = createPulmuBroker(() => [w],undefined,ready.resolve,undefined,{},packs);
    update(w,{kind:"pulmuImage",image:{...image,bundled:true}});
    assert.equal(messages.length,0);
    update.hot(w,pc+1n);
    if (unmap) update(w,{kind:"pulmuForget",base:image.base});
    fetch.resolve(new Response(data));
    if (unmap) {
      await packs.find(image.key,0x10f0);
      assert.deepEqual(messages.map(m => m.forget?.base),[image.base]);
      continue;
    }
    assert.deepEqual((await hot.promise).rvas,[0x10f0]);
    update(w,dllRequest);
    assert.equal((await ready.promise).cache,"pack");
    assert.ok(messages.at(-1).module instanceof WebAssembly.Module);
  }
});

test("only the loader's bundled mapping can request precompiled DLL code", async () => {
  for (const bundled of [false,true]) {
    const messages = [], published = Promise.withResolvers();
    const w = {jitNotifications:new Int32Array(new SharedArrayBuffer(4)),postMessage:m => messages.push(m)};
    const update = createPulmuBroker(() => [w], (msg,reply) => {
      if (msg.kind === "pulmuRead") reply({rvas:[]});
      if (msg.kind === "pulmuCompile") {
        assert.equal(bundled,false);
        reply({module,span:3,precompiled:false});
      }
    }, published.resolve, undefined, dllTable());
    update(w,{kind:"pulmuImage",image:{...image,main:false,bundled}});
    assert.deepEqual(messages.map(m => m.reason),bundled ? ["builtin"] : []);
    update(w,{...dllRequest,bundled:!bundled});
    assert.equal((await published.promise).precompiled,bundled);
    assert.equal(messages.at(-1).precompiled,bundled);
  }
});

test("the JIT prepares and shares packaged entries even with background compilation disabled", async () => {
  const messages = [], published = Promise.withResolvers();
  const w = {jitNotifications:new Int32Array(new SharedArrayBuffer(4)),postMessage:m => messages.push(m)};
  const other = {...w};
  const update = createPulmuBroker(() => [w,other], undefined, published.resolve, undefined, dllTable());
  update(w,{kind:"pulmuImage", image});
  update.hot(w,pc);
  assert.equal(messages.length,0);
  update(w,{kind:"pulmuImage", image:{...image,main:false,bundled:true}});
  assert.deepEqual(messages.map(m => [m.reason,m.rvas]),[["builtin",[0x10f0]]]);
  update(w,{...dllRequest,mapping:messages[0].image.mapping});
  update.hot(other,pc-1n);
  update.hot(other,pc+3n);
  assert.ok((await published.promise).precompiled);
  assert.equal(messages.length,2);
  update.hot(other,pc+2n);
  assert.equal(messages.length,3);
  assert.ok(messages[1].module instanceof WebAssembly.Module);
  assert.equal(messages[1].module,messages[2].module);
  assert.equal(messages[2].pc,pc);
});

test("lazy embedded accessors wait for a hot address or profile hit before browser compilation", async () => {
  for (const profile of [false,true]) {
    const messages = [], ready = Promise.withResolvers(), table = dllTable();
    const entry = table[image.key][0x10f0];
    entry.lazy = true;
    const worker = {jitNotifications:new Int32Array(new SharedArrayBuffer(4)),postMessage:m => messages.push(m)};
    const read = (msg,reply) => {
      assert.equal(msg.kind,"pulmuRead");
      reply({rvas:[0x10f0]});
    };
    const update = createPulmuBroker(() => [worker],profile ? read : undefined,ready.resolve,undefined,table);
    update(worker,{kind:"pulmuImage",image:{...image,main:false,bundled:true}});
    if (!profile) {
      assert.equal(messages.length,0);
      update.hot(worker,pc+1n);
    }
    assert.deepEqual(messages.map(m=>[m.reason,m.rvas]),[[profile?"profile":"builtin",[0x10f0]]]);
    assert.equal(entry.module,undefined);
    update(worker,dllRequest);
    assert.equal((await ready.promise).cache,"inline");
    assert.ok(messages.at(-1).module instanceof WebAssembly.Module);
  }
});

test("a changed DLL snapshot uses the live compiler only if enabled", async () => {
  for (const dynamic of [false,true]) {
    const messages = [], jobs = [];
    const w = {jitNotifications:new Int32Array(new SharedArrayBuffer(4)),postMessage:m => messages.push(m)};
    const compile = (msg,reply) => {
      if (msg.kind === "pulmuRead") return reply({});
      jobs.push(msg);
      reply({module,span:3});
    };
    const update = createPulmuBroker(() => [w],dynamic ? compile : undefined,undefined,undefined,dllTable());
    update(w,{kind:"pulmuImage",image:{...image,main:false,bundled:true}});
    update(w,{...dllRequest,bytes:new Uint8Array([1,2,4])});
    await Promise.resolve();
    assert.deepEqual(jobs.map(j => [...j.bytes]),dynamic ? [[1,2,4]] : []);
    assert.equal(messages.filter(m => m.module).length, Number(dynamic));
  }
});

test("unloading a DLL cancels packaged modules still compiling in the browser", async () => {
  const messages = [], pending = Promise.withResolvers(), table = dllTable();
  table[image.key][0x10f0].module = pending.promise;
  const w = {jitNotifications:new Int32Array(new SharedArrayBuffer(4)),postMessage:m => messages.push(m)};
  const update = createPulmuBroker(() => [w],undefined,undefined,undefined,table);
  update(w,{kind:"pulmuImage",image:{...image,main:false,bundled:true}});
  update(w,dllRequest);
  update(w,{kind:"pulmuForget",base:image.base});
  update(w,{kind:"pulmuImage",image:{...image,main:false,bundled:false}});
  pending.resolve(module);
  await new Promise(resolve => setImmediate(resolve));
  assert.deepEqual(messages.map(m=>m.reason ?? m.forget?.base),["builtin",image.base]);
});

test("a packaged-only client ignores unrelated images and never requests a launch profile", () => {
  const requests = [];
  const client = createPulmuClient(m=>requests.push(m),false,[image.key]);
  client.image({},image);
  client.image({},{...image,main:false,bundled:true,key:"elsewhere"});
  client.image({},{...image,main:false,bundled:true});
  assert.equal(client.learn(pc,pc+1n,3,true),0);
  assert.deepEqual(requests.map(m=>m.kind),["pulmuImage"]);
});

test("workers reclaim Wasm table slots without removing unrelated functions", () => {
  const live = new Map(), messages = [];
  const client = createPulmuClient(msg => messages.push(msg));
  const core = {
    ...mapped(), pulmuTable:new WebAssembly.Table({element:"anyfunc", initial:0}),
    installPulmu(pc, slot) { live.set(pc,slot); return true; },
    uninstallPulmu(pc) { live.delete(pc); },
  };
  const other = image.base + 0x7000n;
  client.enqueue({pc:other,span:1,module,version:1});
  for (let i = 0; i < 20; ++i) {
    client.enqueue({pc,span:1,module,version:i+2});
    client.install(core);
    assert.equal(live.size,2);
    assert.equal(core.pulmuTable.length,2);
    assert.equal(typeof core.pulmuTable.get(1),"function");
    if (i & 1) {
      live.delete(pc);
      client.retire(core,pc);
      assert.equal(messages.pop().version,i+2);
    } else {
      client.forget(image.base);
      assert.deepEqual(messages.pop(),{kind:"pulmuForget",base:image.base});
      client.enqueue({forget:image});
      client.install(core);
    }
    assert.equal(live.size,1);
    assert.equal(live.get(other),0);
    assert.equal(core.pulmuTable.get(1),null);
  }
});

function pair(second = {}) {
  const messages = [], cycles = [];
  const client = createPulmuClient(msg => messages.push(msg));
  const core = {
    ...mapped(), pulmuTable:new WebAssembly.Table({element:"anyfunc",initial:0}),
    installPulmu() { return true; },
    installPulmuCycle(pc,slot) { cycles.push([pc,slot]); return true; },
    uninstallPulmu() {},
  };
  const next = image.base + 0x2000n;
  const a = {pc, rva:0x10f0, span:5, prefix:2, module, version:1};
  const b = {pc:next, rva:0x2000, span:3, module, version:2, ...second};
  client.enqueue(a);
  client.enqueue(b);
  client.install(core);
  function observe() {
    return [[pc,next,2n],[next,pc,3n],[pc,next,2n],[next,pc,3n]].map((edge,i) =>
      client.learn(...edge,i === 0));
  }
  return {client,core,a,b,next,observe,messages,cycles};
}

// Keep scheduler pauses during module instantiation out of profitability
// fixtures. The separate cost test below charges the installation explicitly.
function investmentTest(name, run) {
  test(name, t => {
    let now = 0;
    t.mock.method(performance,"now",() => now += 0.05);
    run();
  });
}

test("a slow installation can exhaust a profitable caller's savings", t => {
  let now = 0;
  t.mock.method(performance,"now",() => now);
  const {client,core,a,b} = pair();
  core.installPulmu = () => { now += 1; return true; };
  client.enqueue({...a,version:3,tier:"tier1",opportunities:16,elapsed:0.1,wasmBytes:512});
  client.install(core);
  const observe = ms => client.observe(a.pc,b.pc,1000000,1000,1,900,ms);
  assert.equal(observe(20),1); // 0.8 ms would pay for compilation alone.
  assert.equal(observe(40),3); // 1.6 ms pays for both costs.
});

investmentTest("a promotion needs sustained work, good guards and a fresh snapshot between slices", () => {
  for (const retire of [true,false]) {
    const {client,core,a,b,messages} = pair();
    client.enqueue({...a,version:3,tier:"tier1",opportunities:3,elapsed:0.25,wasmBytes:4096,entryCharge:3});
    client.install(core);
    const decide = (misses,ms) => client.observe(a.pc,b.pc,1000000,100,misses,92,ms);
    assert.equal(decide(0,0.1),1);
    assert.equal(decide(500,50),1);
    assert.equal(decide(0,50),0);
    assert.equal(messages.length,0);
    if (retire) client.retire(core,a.pc);
    new Uint8Array(core.memory.buffer).set([8,7,6,5,4],a.rva-a.prefix);
    client.install(core);
    if (retire) {
      assert.deepEqual(messages.map(m=>m.kind),["pulmuRetire"]);
      continue;
    }
    const [job] = messages;
    assert.equal(job.kind,"pulmuPromote");
    assert.equal(job.version,3);
    assert.ok(job.profile.costMs < job.profile.savedMs);
    assert.deepEqual([...job.bytes],[8,7,6,5,4]);
    assert.equal(job.offset,2);
    client.enqueue({...a,version:4,tier:"tier2"});
    client.install(core);
    assert.equal(core.pulmuTable.length,2);
    assert.equal(decide(0,0.1),0);
  }
});

test("a pending promotion leaves Tier 1 callable and only a hot replacement updates its launch hint", () => {
  for (const outcome of ["success","unloaded","unchanged","stale","different span"]) {
    const w = () => ({messages:[],jitNotifications:new Int32Array(new SharedArrayBuffer(4)),
      postMessage(m) { this.messages.push(m); }});
    const a = w(), b = w(), jobs = [], hints = [];
    let cancelled = 0;
    const update = createPulmuBroker(() => [a,b], (msg,reply) => {
      if (msg.kind === "pulmuRead") return reply({});
      if (msg.kind === "pulmuLearn") return hints.push(msg);
      jobs.push({msg,reply});
      return {cancel:() => ++cancelled};
    });
    update(a,{kind:"pulmuImage",image});
    update(a,dllRequest);
    jobs.shift().reply({module,tier:"tier1",opportunities:2,span:3});
    const {version} = a.messages[0];
    update(a,{kind:"pulmuLearn",pc,version});
    const request = {kind:"pulmuPromote",pc,version,bytes:dllRequest.bytes,offset:0};
    update(a,request);
    update(a,request);
    assert.equal(jobs.length,1);
    assert.equal(jobs[0].msg.tier,"tier2");
    update(b,dllRequest);
    assert.equal(b.messages[0].tier,"tier1");
    if (outcome === "unloaded") update(a,{kind:"pulmuForget",base:image.base});
    if (outcome === "stale") update(a,{kind:"pulmuRetire",pc,version});
    jobs[0].reply(outcome === "unchanged" ? {} :
      {module,tier:"tier2",span:outcome === "different span" ? 2 : 3});
    assert.equal(cancelled,Number(outcome === "unloaded" || outcome === "stale"));
    assert.equal(hints.length,1);
    for (const worker of [a,b])
      assert.equal(worker.messages.some(m=>m.tier==="tier2"),outcome==="success");
    if (outcome !== "success") continue;
    const replacement = a.messages.at(-1);
    assert.ok(replacement.version > version);
    update(a,{kind:"pulmuLearn",pc,version});
    assert.equal(hints.length,1);
    for (const worker of [a,b]) update(worker,{kind:"pulmuLearn",pc,version:replacement.version});
    assert.equal(hints.length,2);
    assert.equal(hints[1].tier,"tier2");
    assert.equal(hints[1].update,true);
  }
});

test("layout votes preserve only relative same-image exits on promotion and replay", () => {
  for (const next of [pc-23n,pc+0x200000000n]) {
    const jobs = [], writes = [], received = [];
    const w = {jitNotifications:new Int32Array(new SharedArrayBuffer(4)),postMessage:m => received.push(m)};
    const broker = createPulmuBroker(() => [w], (msg,reply) => {
      if (msg.kind === "pulmuRead") return reply({});
      if (msg.kind === "pulmuLearn") return writes.push(msg);
      jobs.push({msg,reply});
    });
    broker(w,{kind:"pulmuImage",image});
    broker(w,dllRequest);
    jobs.shift().reply({module,tier:"tier1",opportunities:1,span:3});
    const {version} = received.pop();
    broker(w,{kind:"pulmuPromote",pc,version,bytes:dllRequest.bytes,offset:0,profile:{length:2,next}});
    const {msg,reply} = jobs.shift();
    const layout = {length:2,delta:next<pc ? -23 : 0};
    assert.deepEqual(msg.layout,layout);
    reply({module,tier:"tier2",layout,span:3});
    broker(w,{kind:"pulmuLearn",pc,version:received.pop().version});
    assert.deepEqual(writes[0].layout,layout);
    const row = {rva:0x10f0,tier:"tier2",layout,runs:1};
    assert.deepEqual(pulmuHints([row]).layouts,[[row.rva,layout]]);
    for (const bad of [{length:0,delta:0},{length:4097,delta:0},{length:1,delta:-5000},
        {length:2,delta:1n},{length:1,delta:0x100000000},null])
      assert.equal(pulmuHints([{...row,layout:bad}]).layouts,undefined);
  }
});

investmentTest("only a stable, profitable import jump forwards into a still live target", () => {
  for (const why of ["stable","cold","polymorphic","unmapped","changed","another thunk"]) {
    const {client,core,a,b,messages,cycles} = pair({opportunities:why === "another thunk" ? 32 : 0});
    const jump = {...a,opportunities:32,tier:"tier1",prefix:0,version:3,elapsed:0.1};
    client.enqueue(jump);
    client.install(core);
    const observe = () => client.observe(pc,b.pc,131072,131072,0,
      why === "polymorphic" ? 42 : 130000,why === "cold" ? 0.01 : 20,1);
    if (why === "unmapped") client.retire(core,b.pc);
    messages.length = 0;
    assert.equal(observe(),Number(why === "cold" || why === "unmapped"));
    if (why === "changed") client.retire(core,b.pc);
    client.install(core);
    const jobs = messages.filter(m => m.kind === "pulmuTrace");
    assert.equal(jobs.length,Number(why === "stable"));
    if (why !== "stable") continue;
    const job = jobs[0];
    assert.equal(job.forward,true);
    assert.deepEqual(job.members.map(m => [m.pc,m.retired]),[[pc,1],[b.pc,1]]);
    core.installPulmuCycle = (key,slot,length) => { cycles.push([key,length]); return 1; };
    client.enqueue({pc,module,members:job.members,forward:true});
    client.install(core);
    assert.deepEqual(cycles,[[pc,2]]);
    client.learn(pc,b.pc,1n,true);
    assert.equal(messages.find(m => m.kind === "pulmuLearn").cycle,undefined);
  }
});

investmentTest("a hot predecessor can join a thunk while the destination keeps a variable length", () => {
  const {client,core,a,b,messages} = pair({opportunities:32,tier:"tier1",elapsed:0.1});
  const target = {...b,pc:pc+0x1800n,rva:0x28f0,version:3,opportunities:0};
  client.enqueue(target);
  client.install(core);
  client.learn(pc,b.pc,3n,true);
  assert.equal(client.observe(b.pc,target.pc,131072,131072,0,130000,25,1),0);
  client.install(core);
  const job = messages.find(m => m.kind === "pulmuTrace");
  assert.equal(job.forward,true);
  assert.deepEqual(job.members.map(m => [m.pc,m.retired]),[[a.pc,3],[b.pc,1],[target.pc,1]]);
});

investmentTest("two callers learn different targets through one polymorphic jump", () => {
  for (const why of ["stable","later profit","changed","removed","replaced","costly","different path"]) {
    const {client,core,a,b,messages} = pair({opportunities:32,tier:"tier1",elapsed:0.1});
    const callers = [0,1].map(i=>({...a,pc:pc+BigInt(i*8),rva:a.rva+i*8,version:3+i,
      opportunities:16,tier:"tier1",elapsed:0.1}));
    const targets = [0,1].map(i=>({...a,pc:pc+BigInt(128+i*8),rva:a.rva+128+i*8,
      version:5+i,wasmBytes:why === "costly" ? 120000 : 200}));
    for (const entry of [...callers,...targets]) client.enqueue(entry);
    client.install(core);
    assert.equal(client.observe(b.pc,targets[0].pc,131072,131072,0,0,25,1),0);
    for (let round=0;round<2;++round) {
      if (round && why === "replaced") {
        for (const t of targets) client.enqueue({...t,version:t.version+2});
        client.install(core);
      }
      for (const [i,from] of callers.entries()) {
        const target = targets[round && why === "changed" ? 1-i : i];
        if (round || why !== "later profit")
          assert.equal(client.observe(from.pc,b.pc,1000000,1000,0,999,20),3);
        assert.equal(client.learn(from.pc,b.pc,round && why === "different path" ? 2n : 3n,false),1);
        client.learn(b.pc,target.pc,1n,false);
        client.learn(target.pc,0n,2n,false);
      }
      if (round && why === "removed") for (const t of targets) client.retire(core,t.pc);
      client.install(core);
      const jobs = messages.filter(m=>m.kind === "pulmuTrace" && m.forward);
      assert.deepEqual(jobs.map(j=>j.members.map(m=>m.pc)),round && ["stable","later profit"].includes(why) ?
        callers.map((from,i)=>[from.pc,b.pc,targets[i].pc]) : [],why);
    }
  }
});

investmentTest("a late import jump keeps a caller observation only while both mappings stay current", () => {
  for (const why of ["current","unload caller","unload thunk","replace caller"]) {
    const {core,a,b} = pair();
    const messages = [], client = createPulmuClient(m => messages.push(m));
    const target = {...b,pc:pc+0x1800n,rva:0x28f0,version:3};
    client.enqueue({...a,tier:"tier1",opportunities:16});
    client.install(core);
    client.learn(pc,b.pc,3n,true);
    if (why.startsWith("unload"))
      client.enqueue({forget:{base:why === "unload caller" ? pc : b.pc,size:8}});
    if (why === "replace caller" || why === "unload caller") {
      if (why === "replace caller") client.retire(core,pc);
      client.enqueue({...a,version:4});
    }
    client.enqueue({...b,opportunities:32,tier:"tier1",elapsed:0.1});
    client.enqueue(target);
    client.install(core);
    client.observe(b.pc,target.pc,131072,131072,0,130000,25,1);
    client.install(core);
    const job = messages.find(m => m.kind === "pulmuTrace");
    assert.deepEqual(job.members.map(m => m.pc),why === "current" ? [pc,b.pc,target.pc] : [b.pc,target.pc],why);
  }
});

investmentTest("only repeated, profitable caller and callee edges earn an open trace", () => {
  for (const why of ["ok","low","foreign","target","length","updated","gap","retired","budget"]) {
    const {client,core,a,b,next,messages} = pair(why === "foreign" ? {rva:0x1000} : {});
    const caller = {...a,version:3,tier:"tier1",opportunities:16,elapsed:0.1,wasmBytes:512};
    client.enqueue(caller);
    client.install(core);
    const end = a.pc + 3n;
    const observe = (balance,ms) => client.observe(a.pc,b.pc,1000000,1000,1,balance,ms);
    const issue = (count = 3n, to = end) => {
      assert.equal(client.learn(pc,next,2n,false),1);
      client.learn(next,to,count,false);
    };
    issue();
    assert.equal(observe(999,0.01),1);
    assert.equal(observe(499,20),0);
    if (why !== "low") assert.equal(observe(900,20),3);
    if (why === "updated") {
      client.enqueue({...b,version:4});
      client.install(core);
    }
    if (why === "gap") {
      client.learn(pc,next,2n,false);
      client.learn(pc,end,1n,false);
    } else issue(why === "length" ? 2n : why === "budget" ? 8n : 3n,why === "target" ? end-1n : end);
    if (why === "retired") client.retire(core,next);
    client.install(core);
    const jobs = messages.filter(m => m.kind === "pulmuTrace");
    if (why !== "ok" && why !== "foreign") {
      assert.equal(jobs.length,0,why);
      continue;
    }
    assert.equal(jobs.length,1);
    assert.equal(jobs[0].end,end);
    assert.deepEqual(jobs[0].members,[{pc,version:3,retired:2},{pc:next,version:2,retired:3}]);
    const installed = [];
    core.installPulmuCycle = (...args) => installed.push(args);
    client.enqueue({pc,module,end,members:jobs[0].members});
    client.install(core);
    assert.deepEqual(installed,[[pc,2,5,true]]);
    client.learn(pc,end,5n,true);
    const hint = messages.pop();
    if (why === "ok") {
      assert.deepEqual(hint.cycle,[[a.rva,2],[b.rva,3]]);
      assert.equal(hint.returnRva,a.rva+3);
    } else {
      assert.equal(hint.cycle,undefined);
      assert.equal(hint.returnRva,undefined);
    }
    // A peer's upgrade does not drop the trace. Invalidating just the
    // trace leaves the upgraded translation callable.
    client.enqueue({...a,version:5,tier:"tier2"});
    client.install(core);
    assert.deepEqual(installed[1],installed[0]);
    client.retire(core,pc,true);
    assert.equal(core.pulmuTable.get(2),null);
    assert.equal(typeof core.pulmuTable.get(0),"function");
    client.learn(pc,end,2n,true);
    assert.equal(messages.pop().cycle,undefined);
  }
});

investmentTest("a varying continuation can rejoin a stable call site without a fixed cycle", () => {
  const {client,core,a,b,next,messages} = pair();
  const end = pc + 3n;
  client.enqueue({...a,version:3,tier:"tier1",opportunities:16});
  client.enqueue({pc:end,rva:a.rva+3,span:12,module,version:4});
  client.install(core);
  function sample(n) {
    client.learn(pc,next,2n,false);
    client.learn(next,end,3n,false);
    client.learn(end,pc,n,false);
  }
  sample(5n);
  assert.equal(client.observe(pc,next,1000000,1000,1,900,20),3);
  sample(6n);
  client.install(core);
  const paths = messages.filter(m => m.kind === "pulmuTrace");
  assert.equal(paths.length,1);
  const [{members}] = paths;
  assert.deepEqual(members.map(m => m.pc),[pc,next,end]);
  client.enqueue({pc,module,end,members});
  client.install(core);
  client.learn(pc,end,77n,true);
  const {returnRva,cycle} = messages.pop();
  assert.deepEqual(pulmuHints([{rva:a.rva,runs:1,cycle,returnRva}]).paths,
    [{members:[[a.rva,2],[b.rva,3],[a.rva+3,6]],returnRva:a.rva+3}]);
});

test("a call at the end of a full lap or a broken path cannot restart sampling", () => {
  const {client,core,a,b,observe,messages} = pair({opportunities:16,tier:"tier1"});
  assert.deepEqual(observe(),[1,1,1,0]);
  client.install(core);
  assert.equal(messages.filter(m=>m.kind === "pulmuTrace").length,1);
  assert.equal(client.learn(a.pc,b.pc,2n,true),1);
  assert.equal(client.learn(b.pc,a.pc,2n,false),1);
  assert.equal(client.learn(a.pc,b.pc,2n,false),1);
  assert.equal(client.learn(b.pc,a.pc,3n,false),0);
});

test("matching laps snapshot live code between slices and keep a separate fallback slot", () => {
  const {client,core,a,b,next,observe,messages,cycles} = pair();
  const table = core.pulmuTable;
  const original = table.get(0);
  assert.deepEqual(observe(),[1,1,1,0]);
  assert.deepEqual(messages,[{kind:"pulmuLearn",pc,version:1,cycle:undefined}]);
  const bytes = new Uint8Array(core.memory.buffer);
  bytes.set([1,2,3,4,5],a.rva-a.prefix);
  bytes.set([6,7,8],b.rva);
  client.install(core);
  const msg = messages.pop();
  assert.equal(msg.kind,"pulmuTrace");
  assert.deepEqual(msg.members,[{pc,version:1,retired:2},{pc:next,version:2,retired:3}]);
  bytes.fill(0);
  const packed = Buffer.from(msg.bytes);
  const header = at => [packed.readBigUInt64LE(at), packed.readUInt16LE(at+8),
    packed.readUInt16LE(at+10), packed.readUInt32LE(at+12)];
  assert.deepEqual(header(0),[a.pc,2,2,5]);
  assert.deepEqual(header(21),[b.pc,0,3,3]);
  assert.deepEqual([...packed.subarray(16,21),...packed.subarray(37)],[1,2,3,4,5,6,7,8]);
  const response = {pc,module,members:msg.members};
  client.enqueue(response);
  client.enqueue(response);
  client.install(core);
  assert.deepEqual(cycles,[[pc,2]]);
  assert.equal(table.get(0),original);
  assert.equal(typeof table.get(2),"function");
  client.learn(pc,pc,32n,true);
  assert.deepEqual(messages.pop(),{kind:"pulmuLearn",pc,version:1,cycle:[[a.rva,2],[b.rva,3]]});
  client.retire(core,pc);
  assert.equal(table.get(0),null);
  assert.equal(table.get(2),null);
  client.enqueue(a);
  client.enqueue(response);
  client.install(core);
  assert.equal(table.length,3);
  client.enqueue({forget:image});
  client.install(core);
  for (let i=0;i<table.length;++i) assert.equal(table.get(i),null);
});

test("alternating jump targets need two full matching periods and replay in order", () => {
  const {client,core,a,b,messages} = pair({opportunities:32});
  const c = {...b,pc:b.pc+16n,rva:b.rva+16,version:3,opportunities:0};
  const d = {...c,pc:c.pc+16n,rva:c.rva+16,version:4};
  client.enqueue(c);
  client.enqueue(d);
  client.install(core);
  const path = [a,b,c,a,b,d];
  const count = e => e === b ? 1 : 2;
  for (let i=0;i<12;++i) {
    const e = path[i%6];
    assert.equal(client.learn(e.pc,path[(i+1)%6].pc,BigInt(count(e)),i===0),i === 11 ? 0 : 1);
    client.install(core);
    assert.equal(messages.length,i === 11 ? 2 : 1);
  }
  const members = path.map(e=>({pc:e.pc,version:e.version,retired:count(e)}));
  assert.deepEqual(messages.pop().members,members);
  client.enqueue({pc,module,members});
  client.install(core);
  client.learn(pc,pc,10n,true);
  const cycle = path.map(e=>[e.rva,count(e)]);
  assert.deepEqual(messages.pop().cycle,cycle);
  const hints = pulmuHints([{rva:a.rva,runs:1,cycle}]);
  assert.deepEqual(hints,{rvas:[a.rva,b.rva,c.rva,d.rva],cycles:[cycle]});
  for (const bad of [cycle.slice(0,3).concat(cycle.slice(0,3)),cycle.map(([rva])=>[rva,2])])
    assert.deepEqual(pulmuHints([{rva:a.rva,runs:1,cycle:bad}]).cycles,[]);
  const fresh = pair({opportunities:32});
  fresh.client.enqueue({image,reason:"profile",...hints});
  fresh.client.enqueue(d);
  fresh.client.install(fresh.core);
  assert.ok(!fresh.messages.some(m=>m.kind === "pulmuTrace"));
  fresh.client.enqueue(c);
  fresh.client.install(fresh.core);
  assert.deepEqual(fresh.messages.pop().members,members);
});

test("a closed EXE and DLL path anchors its profile at the EXE even when the DLL starts the lap", () => {
  const {client,core,a,b,observe,messages} = pair({rva:0x1000,main:true});
  observe();
  client.install(core);
  const {members,pc:head} = messages.pop();
  assert.equal(head,b.pc);
  assert.deepEqual(members.map(m=>m.pc),[b.pc,a.pc]);
  client.enqueue({pc:head,module,members,bases:[image.base]});
  client.install(core);
  client.learn(head,head,15n,true);
  assert.deepEqual(messages.pop(),{kind:"pulmuLearn",pc:head,version:b.version,cycle:undefined,foreign:members});
  client.retire(core,head,true);
  client.learn(head,head,3n,true);
  assert.equal(messages.pop().foreign,undefined);
});

test("unloading a trace member releases only that path and allows a different live lap", () => {
  const {client,core,a,b,observe,messages} = pair({rva:0x1000});
  const installs = [], removals = [];
  core.installPulmuCycle = (...args) => installs.push(args);
  core.uninstallPulmuCycle = pc => removals.push(pc);
  observe();
  client.install(core);
  const {members} = messages.pop();
  client.enqueue({pc,module,members,bases:[image.base+0x1000n]});
  client.install(core);
  const original = core.pulmuTable.get(0);
  assert.deepEqual(installs,[[pc,2,5,false]]);
  client.enqueue({forget:{base:b.pc,size:64}});
  client.install(core);
  assert.deepEqual(removals,[a.pc]);
  assert.equal(core.pulmuTable.get(0),original);
  assert.equal(core.pulmuTable.get(1),null);
  assert.equal(core.pulmuTable.get(2),null);
  client.enqueue({...b,version:4});
  client.install(core);
  assert.deepEqual(observe(),[1,1,1,0]);
  client.install(core);
  assert.equal(messages.at(-1).kind,"pulmuTrace");
  assert.equal(messages.at(-1).members[1].version,4);
});

test("traces across images never save a DLL's address in a caller profile", () => {
  const {client,core,observe,messages,cycles} = pair({rva:0x1000});
  observe();
  client.install(core);
  const {members} = messages.pop();
  client.enqueue({pc,module,members});
  client.install(core);
  assert.deepEqual(cycles,[[pc,2]]);
  client.learn(pc,pc,32n,true);
  assert.deepEqual(messages.pop(),{kind:"pulmuLearn",pc,version:1,cycle:undefined});
});

test("sampling stops on broken paths and ignores stale translations or unavailable pages", () => {
  for (const why of ["gap","count","same","large","unmapped","retired","replaced"]) {
    const {client,core,next,b,observe,messages,cycles} = pair(
      why === "large" ? {span:4096} : {});
    if (why === "gap" || why === "count" || why === "same") {
      assert.equal(client.learn(pc,next,2n,true),1);
      if (why === "gap") assert.equal(client.learn(pc,next,2n,false),0);
      if (why === "same") assert.equal(client.learn(next,next,2n,false),0);
      if (why === "count") {
        assert.equal(client.learn(next,pc,2n,false),1);
        assert.equal(client.learn(pc,next,1n,false),0);
      }
    } else observe();
    if (why === "unmapped") core.linearCode = () => 0n;
    if (why === "retired") client.retire(core,next);
    client.install(core);
    if (why === "replaced") {
      const {members} = messages.pop();
      assert.equal(members.length,2);
      client.enqueue({...b,version:3});
      client.enqueue({pc,module,members});
      client.install(core);
    }
    assert.equal(messages.some(m => m.kind === "pulmuTrace"),false,why);
    assert.equal(cycles.length,0,why);
  }
});

test("the broker publishes only to the observing thread while all member versions are live", () => {
  const make = () => ({messages:[], jitNotifications:new Int32Array(new SharedArrayBuffer(4)),
    postMessage(msg) { this.messages.push(msg); }});
  const a = make(), b = make(), jobs = [], events = [];
  const broker = createPulmuBroker(() => [a,b], (msg, done) => {
    if (msg.kind === "pulmuCompile") done({module,span:3});
    if (msg.kind === "pulmuTrace") jobs.push(done);
  }, e => events.push(e));
  broker(a,{kind:"pulmuImage",image});
  const members = [0x10f0,0x2000].map(rva => {
    const pc = image.base + BigInt(rva);
    for (const w of [a,b]) broker(w,{kind:"pulmuCompile",pc,key:image.key,rva});
    const {version} = a.messages.pop();
    assert.equal(b.messages.pop().version,version);
    return {pc,version};
  });
  const trace = {kind:"pulmuTrace",pc,members};
  broker(a,trace);
  const metrics = {timings:{trace:0.6}, browserMs:0.4, wasmBytes:500};
  jobs.shift()({module,elapsed:1,metrics});
  assert.deepEqual(a.messages.pop(),{kind:"pulmu",pc,module,members});
  assert.deepEqual(events.pop(),{kind:"pulmuCycle",pc,length:2,elapsed:1,replay:false,metrics});
  assert.equal(b.messages.length,0);
  broker(a,trace);
  broker(b,{kind:"pulmuRetire",...members[1]});
  jobs.shift()({module});
  broker(a,trace);
  assert.equal(jobs.length,0);
  assert.equal(a.messages.length,0);
});

test("a hot trace compiles with relative addresses and binds each independent image on installation", () => {
  const messages = [], jobs = [], learns = [];
  const w = {jitNotifications:new Int32Array(1),postMessage:m => messages.push(m)};
  const sibling = {...w};
  const broker = createPulmuBroker(() => [w,sibling],(m,done,base,trace) => {
    if (m.kind === "pulmuCompile") done({module,span:3});
    if (m.kind === "pulmuLearn") learns.push({base,trace});
    if (m.kind === "pulmuTrace") {
      jobs.push(m);
      done({module});
    }
  });
  for (const base of [image.base,0x230000000n,0x370000000n]) {
    const foreign = base === 0x370000000n;
    broker(w,{kind:"pulmuImage",image:{...image,base}});
    const other = foreign ? base+0x100000n : base;
    if (foreign) broker(w,{kind:"pulmuImage",image:{...image,base:other}});
    const bytes = new Uint8Array(38), view = new DataView(bytes.buffer);
    const cycle = [[0x10f0,2],[0x2000,1]];
    const members = cycle.map(([rva,retired],i) => {
      const pc = (i ? other : base)+BigInt(rva);
      broker(w,{kind:"pulmuCompile",pc,key:image.key,rva});
      view.setBigUint64(19*i,pc,true);
      view.setUint16(19*i+10,retired,true);
      view.setUint32(19*i+12,3,true);
      return {pc,retired,version:messages.pop().version};
    });
    const {pc,version} = members[0], end = pc+2n;
    broker(w,{kind:"pulmuTrace",pc,members,bytes,end});
    const installed = messages.pop();
    assert.equal(installed.end,end);
    const job = jobs.at(-1);
    if (foreign) {
      assert.deepEqual(installed.bases,[other]);
      assert.deepEqual(job.images,[image.key]);
      assert.equal(job.tier,"trace");
      assert.equal(job.end,0x10f2n);
      assert.equal(new DataView(job.bytes.buffer).getBigUint64(19,true),0x100002000n);
      continue;
    }
    assert.equal(job.tier,"trace");
    assert.equal(job.rva,0x10f0);
    assert.equal(job.end,0x10f2n);
    assert.deepEqual(job.bytes,jobs[0].bytes);
    assert.equal(view.getBigUint64(0,true),pc);
    const normalized = new DataView(job.bytes.buffer);
    assert.equal(normalized.getBigUint64(0,true),0x10f0n);
    assert.equal(normalized.getBigUint64(19,true),0x2000n);
    const learn = {kind:"pulmuLearn",pc,version};
    broker(sibling,learn);
    assert.equal(learns.at(-1).trace,undefined);
    broker(w,{...learn,cycle,returnRva:0x10f2});
    assert.equal(learns.at(-1).trace,module);
  }
});

test("an observed first exit can schedule a live callee without claiming heat or following another hop", () => {
  const {client,core,a,b,messages} = pair();
  const installed = [];
  core.installPulmu = (...args) => installed.push(args);
  client.enqueue({...a,version:3,tier:"tier1",opportunities:16,follow:true});
  client.install(core);
  assert.equal(installed[0][4],6);
  assert.equal(client.learn(pc,b.pc,2n,2),0);
  assert.equal(messages.length,0);
  const next = image.base+0x3000n;
  assert.equal(client.learn(pc,next,2n,2),0);
  assert.deepEqual(messages,[{kind:"pulmuFollow",pc,next,version:3}]);
  for (const reason of ["hot","resume","profile","follow"]) {
    const out = [];
    const w = {jitNotifications:new Int32Array(1),postMessage:m=>out.push(m)};
    const broker = createPulmuBroker(()=>[w],(m,done)=>{
      if (m.kind === "pulmuCompile") done({module,span:3,callEnd:2,prefix:2});
      assert.notEqual(m.kind,"pulmuLearn");
    });
    broker(w,{kind:"pulmuImage",image});
    broker(w,{kind:"pulmuCompile",pc,key:image.key,rva:a.rva,reason});
    const {version} = out.shift();
    broker(w,messages[0]);
    broker(w,{...messages[0],version,next:image.base+BigInt(image.size)});
    assert.equal(out.length,0);
    broker(w,{...messages[0],version});
    assert.deepEqual(out.map(m=>[m.reason,m.rvas]),["hot","resume"].includes(reason) ? [["follow",[0x3000]]] : []);
  }
});

test("a return-site hint follows one hot call without starting a chain or escaping the source image", () => {
  for (const which of ["hot","resume","profile","same","end","outside","invalid","multiple"]) {
    const rva = which === "outside" ? image.size-5 : 0x10f0;
    const pc = image.base+BigInt(rva);
    const messages = [];
    const w = {jitNotifications:new Int32Array(1),postMessage:m=>messages.push(m)};
    const callEnd = {same:3,end:8,outside:8,invalid:9,multiple:0}[which] ?? 2;
    const broker = createPulmuBroker(()=>[w], (m,done)=>{
      if (m.kind === "pulmuCompile") done({module,span:8,prefix:3,callEnd});
    });
    broker(w,{kind:"pulmuImage",image});
    broker(w,{kind:"pulmuCompile",pc,key:image.key,rva,
      reason:["resume","profile"].includes(which) ? which : "hot"});
    const {version} = messages.shift();
    const targets = () => messages.flatMap(m=>m.reason === "resume" ? m.rvas : []);
    assert.deepEqual(targets(),which === "hot" ? [rva-1] : [],which);
    messages.length = 0;
    const hint = {kind:"pulmuLearn",pc,version};
    broker(w,hint);
    broker(w,hint);
    assert.deepEqual(targets(),["hot","resume","profile"].includes(which) ? [rva-1] : [],which);
  }
});

test("a hot successor must belong to a live image and cycle updates count once", () => {
  const messages = [], writes = [];
  const w = {jitNotifications:new Int32Array(new SharedArrayBuffer(4)),postMessage:msg => messages.push(msg)};
  const update = createPulmuBroker(() => [w], (msg,done) => {
    if (msg.kind === "pulmuCompile") done({module,span:3});
    if (msg.kind === "pulmuLearn") writes.push(msg);
  });
  update(w,{kind:"pulmuImage",image});
  const other = {...image,key:"other",base:image.base+0x100000n};
  update(w,{kind:"pulmuImage",image:other});
  update(w,{kind:"pulmuCompile",pc,key:image.key,rva:0x10f0});
  const {version} = messages.pop(), next = image.base+0x2000n;
  const learn = {kind:"pulmuLearn",pc,next,version};
  update(w,{...learn,version:version-1});
  assert.equal(messages.length,0);
  update(w,learn);
  assert.deepEqual(messages.pop().rvas,[0x2000]);
  update(w,{...learn,next:other.base+0x2000n});
  assert.equal(messages.pop().image.key,other.key);
  update(w,{...learn,next:other.base+BigInt(other.size)});
  assert.equal(messages.length,0);
  const cycle = [[0x10f0,2],[0x2000,3]];
  for (let i=0;i<2;++i) update(w,{kind:"pulmuLearn",pc,version,cycle});
  assert.equal(writes.length,2);
  assert.equal(writes[0].update,false);
  assert.equal(writes[1].update,true);
  assert.deepEqual(writes[1].cycle,cycle);
});

test("final telemetry includes the CPU charge of threads with no translations", () => {
  const events = [];
  const client = createPulmuClient(event => events.push(event), true);
  const core = {
    threadInstructionCharge: () => 512n, pulmuCalls: () => 0n,
    pulmuRetired: () => 0n, pulmuCycleRetired: () => 0n, pulmuPrecompiledRetired: () => 0n, pulmuPackedRetired: () => 0n,
    pulmuTier2Retired: () => 0n, pulmuInlinedRetired: () => 0n,
    builtinLeafCalls: () => 12n, pulmuMisses: () => 0n,
    cpuMs: () => 5, pulmuMs: () => 0, serviceMs: () => 2,
  };
  client.report(core);
  assert.equal(events.length,0);
  client.report(core,true);
  assert.deepEqual(events,[{kind:"pulmuStats", installed:0, calls:0n, retired:0n, charged:512n,
    cycleRetired:0n, inlinedRetired:0n, precompiledRetired:0n, packedRetired:0n, tier2Retired:0n, builtinCalls:12n, misses:0n, invalidated:0, final:true,
    cpuMs:5, pulmuMs:0, serviceMs:2, installMs:0}]);
  createPulmuClient(event => events.push(event)).report(core,true);
  assert.equal(events.length,1);
});

test("per-entry times survive promotions, unload, and later reports without a detailed snapshot", () => {
  const target = {}, collect = collectPulmu(target);
  let total = 0n, reads = 0;
  const worker = {};
  const broker = createPulmuBroker(() => [worker],undefined,event => collect({...event,group:1,pid:32,tid:36}));
  const client = createPulmuClient(event => broker(worker,event),true);
  const core = {
    ...mapped(), pulmuTable:new WebAssembly.Table({element:"anyfunc",initial:0}),
    installPulmu() { return true; }, uninstallPulmu() {},
    threadInstructionCharge:() => total, pulmuCalls:() => 3n, pulmuRetired:() => total,
    pulmuCycleRetired:() => 0n, pulmuPrecompiledRetired:() => 0n, pulmuPackedRetired:() => 0n,
    pulmuTier2Retired:() => 0n, pulmuInlinedRetired:() => 0n, builtinLeafCalls:() => 0n,
    pulmuMisses:() => 0n, cpuMs:() => 8, pulmuMs:() => 5, serviceMs:() => 1,
    pulmuEntryStats(key) { assert.equal(key,pc); return 256n; },
    pulmuChangedStats() { return ++reads === 1 ? 256n : 0n; },
  };
  const translation = {pc,imageName:"test.exe",rva:0x10f0,span:5,module};
  client.enqueue({...translation,tier:"tier1",packKey:image.key});
  client.install(core);
  const counts = new BigUint64Array(core.memory.buffer,256,5);
  new BigUint64Array(core.memory.buffer,320,2).set([pc,0n]);
  new BigUint64Array(core.memory.buffer,336,2).set([31n,7n]);
  const time = new Float64Array(core.memory.buffer,296,1);
  counts.set([2n,10n,0n,0n,5n]);
  time[0] = 3;
  total = 10n;
  client.report(core);
  ++total;
  client.report(core);
  assert.equal(reads,2);
  assert.equal(target.pulmuFunctions()[0].retired,"10");
  assert.equal(target.pulmuFunctions()[0].skipped,"31");
  assert.equal(target.pulmuFunctions()[0].shortBudget,"7");
  assert.equal(target.pulmuFunctions()[0].training,undefined);
  client.learn(pc,pc,5n,1);
  client.enqueue({...translation,tier:"tier2",cache:"memory"});
  client.install(core);
  counts.set([1n,8n,1n,8n,8n]);
  time[0] = 2;
  client.enqueue({forget:image});
  client.install(core);
  counts.fill(0n);
  total = 18n;
  client.report(core,true);
  assert.deepEqual(target.pulmuFunctions()[0].training,{key:image.key,length:0,balance:"0",hot:true});
  assert.equal(target.pulmuFunctions()[1].training,undefined);
  assert.deepEqual(target.pulmuFunctions().map(row =>
    [row.image,row.tier,row.cache,row.retired,row.traced,row.misses,row.elapsed]),[
    ["test.exe","tier1",undefined,"10","0","0",3],
    ["test.exe","tier2","memory","8","8","1",2],
  ]);
});

test("a new first call to an earlier compiled slot preserves instance numbers across snapshots", () => {
  const target = {}, collect = collectPulmu(target);
  const report = entries => collect({kind:"pulmuStats",group:2,pid:32,tid:36,entries});
  const row = instance => ({pc:0x140001000n,instance,rva:4096,tier:"tier1",
    retired:1n,calls:1n,misses:0n,traced:0n,longest:1n,elapsed:0});
  const blockCounts=[[0,3,9,8],[12,2,1,-1]];
  report([{...row(9),blockCounts}]);
  assert.equal(target.pulmuFunctions()[0].instance,9);
  assert.deepEqual(target.pulmuFunctions()[0].blockCounts,blockCounts);
  report([row(0),row(4),row(9)]);
  assert.deepEqual(target.pulmuFunctions().map(e=>e.instance),[0,4,9]);
  assert(target.pulmuFunctions().every(e=>!e.blockCounts));
});

test("a live snapshot keeps each worker's totals with its own most recent function rows", () => {
  const target = {}, collect = collectPulmu(target);
  const report = (tid, count, detailed) => collect({kind:"pulmuStats", group:2, pid:32, tid, final:false,
    calls:count, retired:count, cycleRetired:0n, precompiledRetired:0n, builtinCalls:0n,
    charged:count+5n, cpuMs:Number(count), misses:0n, ...(detailed && {entries:[
      {pc,retired:count,calls:count,misses:0n,traced:0n,longest:1n,elapsed:Number(count)},
    ]})});
  report(12,3n,true);
  report(16,7n,true);
  report(12,23n,false);
  report(20,0n,false);
  const first = target.pulmuSnapshot();
  assert.equal(first.stats.retired,"10");
  assert.equal(first.stats.charged,"25");
  assert.equal(first.stats.execution.cpuMs,10);
  assert.equal(first.stats.threads,3);
  assert.equal(target.pulmuStats().retired,"30");
  report(12,33n,true);
  report(16,11n,false);
  const next = target.pulmuSnapshot();
  assert.equal(next.session,first.session);
  assert.ok(next.capturedMs>=first.capturedMs);
  assert.equal(first.entries[0].thread,"2/32/16");
  assert.equal(next.entries[0].thread,"2/32/12");
  assert.equal(first.entries[0].instance,next.entries[1].instance);
  assert.equal(next.stats.retired,"40");
  assert.equal(next.stats.execution.cpuMs,40);
  assert.equal(target.pulmuStats().retired,"44");
  for (const snapshot of [first,next]) {
    assert.equal(snapshot.stats.calls,String(snapshot.entries.reduce((sum,r)=>sum+BigInt(r.calls),0n)));
    assert.ok(snapshot.threads.every(t=>t.retired===t.attributed));
  }
});

test("closing a process publishes the last slice of every unfinished worker exactly once", () => {
  const target = {}, collect = collectPulmu(target);
  const workers = [{},{},{}], updates = [];
  const broker = createPulmuBroker(() => workers,undefined,event => {
    assert.equal(event.changes,undefined);
    updates.push(event);
    collect({...event,group:8,pid:40});
  });
  function notify(tid,retired,changes,final=false) {
    broker(workers[tid],{kind:"pulmuStats",tid,final,retired,charged:retired+1n,cpuMs:9,changes});
  }
  const count = retired => ({pc,retired,calls:2n,misses:0n,traced:0n,longest:retired,elapsed:2});
  for (const tid of [0,1,2]) notify(tid,3n,[[1,count(3n)]]);
  notify(0,27n,[[1,count(12n)],[2,count(15n)]]);
  notify(1,9n,[[1,count(9n)]],true);
  assert.equal(target.pulmuThreads()[0].attributed,"3");
  broker.close();
  broker.close();
  assert.equal(updates.length,6);
  assert.deepEqual(target.pulmuThreads().map(r=>[r.thread,r.final,r.retired,r.attributed]),[
    ["8/40/0",false,"27","27"],["8/40/1",true,"9","9"],["8/40/2",false,"3","3"],
  ]);
});

test("launch hints validate instruction counts, include every member and preserve old profiles", () => {
  const cycle = [[0x10f0,2],[0x2000,3]];
  const row = {rva:0x10f0,runs:2};
  const old = {rva:0x1040,runs:4};
  assert.deepEqual(pulmuHints([null,{...row,tier:"tier2"},{...old,tier:"bogus"}]), {
    rvas:[old.rva,row.rva],cycles:[],advanced:[row.rva],
  });
  assert.deepEqual(pulmuHints([{...row,cycle},old]), {rvas:[old.rva,row.rva,0x2000],cycles:[cycle]});
  for (const bad of [
    null, [cycle[0]], [cycle[1],cycle[0]], [cycle[0],cycle[0]], [cycle[0],null],
    ...[-1,0,1.5,4096,NaN,"1"].map(n => [cycle[0],[0x2000,n]]),
    ...[-1,0x100000000,0.5,NaN,"0"].map(n => [cycle[0],[n,2]]),
  ]) {
    assert.deepEqual(pulmuHints([{...row,cycle:bad},old]), {rvas:[old.rva,row.rva],cycles:[]});
  }
});

test("inlined profile continuations are range checked, relocated and replayed once", () => {
  const {core,a,b} = pair();
  const cycle = [[a.rva,2],[b.rva,3]];
  const row = {rva:a.rva,cycle,runs:4,returnRva:a.rva+3};
  const hints = pulmuHints([row]);
  assert.deepEqual(hints,{rvas:[a.rva,b.rva],cycles:[],paths:[{members:cycle,returnRva:a.rva+3}]});
  for (const returnRva of [null,NaN,0x100000000,-1,a.rva,a.rva+4097,0.5,"3"])
    assert.deepEqual(pulmuHints([{...row,returnRva}]),{rvas:[a.rva],cycles:[]});
  const jobs = [], client = createPulmuClient(msg => jobs.push(msg));
  client.enqueue({...hints,image,reason:"profile"});
  client.enqueue(b);
  client.enqueue(a);
  client.install(core);
  const paths = jobs.filter(m => m.kind === "pulmuTrace");
  assert.equal(paths.length,1);
  assert.equal(paths[0].end,pc+3n);
  assert.equal(paths[0].replay,true);
});

test("bound cycles and open calls require every image and keep equal RVAs in distinct DLLs separate", () => {
  const exe = image, left = {...image,main:false,base:0x700000000n,key:"left"};
  const right = {...left,base:0x100000n,key:"right"};
  const cycle = [[0x10f0,1],[0x10f0,2,"left"],[0x10f0,3,"right"],[0x3000,4,"left"]];
  const row = {rva:0x10f0,runs:1,cycle};
  const hints = pulmuHints([row]);
  assert.deepEqual(hints.rvas,[row.rva]);
  assert.deepEqual(hints.bound,[{members:cycle,returnRva:undefined}]);
  assert.deepEqual(hints.cycles,[]);
  for (const bad of [[cycle[1],cycle[0]],[...cycle,cycle[1]],
    ...[42,"",null,false].map(key=>[cycle[0],[2,1,key]])])
    assert.equal(pulmuHints([{...row,cycle:bad}]).bound,undefined);
  const open = {...row,cycle:cycle.slice(0,2),returnRva:row.rva+3};
  assert.equal(pulmuHints([{...open,cycle:[...open.cycle,[open.returnRva,1,"left"]]}]).bound,undefined);
  for (const order of ["forward","reverse","interrupted","wrong","short","ambiguous","open"]) {
    const messages = [];
    const w = {jitNotifications:new Int32Array(1),postMessage:m=>messages.push(m)};
    const broker = createPulmuBroker(()=>[w],(m,done)=>done(m.key === exe.key ?
      (order === "open" ? pulmuHints([open]) : hints) : {}));
    const load = image => broker(w,{kind:"pulmuImage",image});
    if (order === "reverse") load(right);
    load(exe);
    load(left);
    if (order === "ambiguous") load({...left,base:0x220000000n});
    if (order === "interrupted") broker(w,{kind:"pulmuForget",base:exe.base});
    if (!["open","reverse"].includes(order))
      load(order === "wrong" ? {...right,key:"unrelated"} : order === "short" ? {...right,size:10} : right);
    const jobs = messages.filter(m=>m.boundPath);
    assert.equal(jobs.length,Number(["forward","reverse","open"].includes(order)),order);
    if (!jobs.length) continue;
    const expected = [exe.base+0x10f0n,left.base+0x10f0n,right.base+0x10f0n,left.base+0x3000n];
    assert.deepEqual(jobs[0].boundPath.members.map(m=>m.pc),order === "open" ? expected.slice(0,2) : expected);
    assert.equal(jobs[0].boundPath.end,order === "open" ? exe.base+0x10f3n : undefined);
    assert.deepEqual(jobs[0].rvas,order === "open" ? [row.rva] : [row.rva,0x3000]);
  }
});

test("only live member versions can describe a bound cycle without process addresses", () => {
  for (const why of ["live","stale","ambiguous"]) {
    const peer = {...image,main:false,key:why === "ambiguous" ? image.key : "dll",base:0x160000000n};
    const messages = [], writes = [];
    const w = {jitNotifications:new Int32Array(1),postMessage:m=>messages.push(m)};
    const broker = createPulmuBroker(()=>[w],(m,done)=>{
      if (m.kind === "pulmuLearn") writes.push(m);
      if (m.kind === "pulmuCompile") done({module,span:3});
    });
    const members = [image,peer].map((owner,i)=>{
      const pc = owner.base+0x10f0n;
      broker(w,{kind:"pulmuImage",image:owner});
      broker(w,{kind:"pulmuCompile",pc,key:owner.key,rva:0x10f0});
      return {pc,version:messages.pop().version,retired:i+1};
    });
    if (why === "stale") broker(w,{kind:"pulmuForget",base:peer.base});
    broker(w,{kind:"pulmuLearn",...members[0],foreign:members});
    assert.deepEqual(writes[0].cycle,why === "live" ? [[0x10f0,1],[0x10f0,2,"dll"]] : undefined);
  }
});

test("live import paths learn only RVAs and resolve relocated EXEs and DLLs in either order", () => {
  const origin = {...image,main:false};
  const callee = {...origin,base:origin.base+0x100000000n,key:"lib"};
  const entries = [[origin,0x10f0,4],[origin,0x2000,1],[callee,0x1010,1]];
  const messages = [], writes = [];
  const w = {jitNotifications:new Int32Array(1),postMessage:m=>messages.push(m)};
  const broker = createPulmuBroker(() => [w],(m,done)=>{
    if (m.kind === "pulmuRead") return done({});
    if (m.kind === "pulmuLearn") return writes.push(m);
    done({module,span:7});
  });
  for (const image of [origin,callee]) broker(w,{kind:"pulmuImage",image});
  const members = entries.map(([image,rva,retired]) => {
    const pc = image.base+BigInt(rva);
    broker(w,{kind:"pulmuCompile",pc,rva,key:image.key});
    return {pc,retired,version:messages.pop().version};
  });
  const learn = {kind:"pulmuLearn",pc,version:members[0].version};
  broker(w,learn);
  broker(w,{...learn,forward:members.map((m,i) => i === 2 ? {...m,version:-1} : m)});
  assert.equal(writes.length,1);
  broker(w,{...learn,forward:members});
  assert.equal(writes.length,2);
  const {forward,update,rva} = writes.at(-1);
  assert.equal(update,true);
  assert.deepEqual(forward,{jump:0x2000,length:4,key:"lib",target:0x1010});
  broker(w,{kind:"pulmuLearn",pc:members[1].pc,version:members[1].version,forward:members.slice(1)});
  assert.deepEqual(writes.at(-1).forward,{length:1,key:"lib",target:0x1010});
  const single = pulmuHints([{runs:1,rva:0x2000,forward:writes.at(-1).forward}]);
  assert.deepEqual(single.rvas,[0x2000]);
  assert.equal(single.forwards[0].length,1);
  const row = {runs:1,rva,forward};
  const hints = pulmuHints([row]);
  assert.deepEqual(hints.rvas,[0x10f0,0x2000]);
  for (const invalid of [{jump:rva},{jump:-1},{length:0},{length:64},{target:0x100000000},{key:42},{key:""}])
    assert.equal(pulmuHints([{...row,forward:{...forward,...invalid}}]).forwards,undefined);
  const exe = {...origin,base:0x210000000n}, dll = {...callee,base:0x600000n};
  for (const order of ["exe","dll","gone","wrong","short"]) {
    messages.length = 0;
    const bind = createPulmuBroker(()=>[w],(m,done) => done(m.key === exe.key ? hints : {}));
    const load = image => bind(w,{kind:"pulmuImage",image});
    if (order === "dll") load(dll);
    load(exe);
    if (order === "gone") bind(w,{kind:"pulmuForget",base:exe.base});
    if (order !== "dll") load(order === "wrong" ? {...dll,key:"different"} :
      order === "short" ? {...dll,size:4096} : dll);
    const requests = messages.filter(m=>m.importPath);
    assert.equal(requests.length,Number(order==="exe" || order==="dll"),order);
    if (requests.length) {
      const expected = [exe.base+0x10f0n,exe.base+0x2000n,dll.base+0x1010n];
      assert.deepEqual(requests[0].importPath.map(m=>m.pc),expected);
      assert.deepEqual(requests[0].rvas,[0x1010]);
    }
  }
});

test("import replay waits for all three live spans and cancels on unload of any participant", () => {
  const {core,a,b} = pair();
  const dest = {...b,rva:0x3100,pc:image.base+0x3100n,version:3};
  const importPath = [a,b,dest].map(({pc},i) => ({pc,retired:i ? 1n : 2n}));
  for (const unload of [false,true]) {
    const messages = [], client = createPulmuClient(m=>messages.push(m));
    client.enqueue({image,rvas:[dest.rva],importPath,reason:"profile"});
    client.enqueue(a);
    client.enqueue(b);
    client.install(core);
    if (unload) {
      client.enqueue({forget:{base:b.pc,size:10}});
      client.enqueue(b);
    }
    client.enqueue(dest);
    client.install(core);
    const jobs = messages.filter(m=>m.kind === "pulmuTrace");
    assert.equal(jobs.length,unload ? 0 : 1);
    if (!unload) assert.ok(jobs[0].replay && jobs[0].forward);
  }
});

test("replaying a cycle waits for its last live translation and forgets incomplete plans", () => {
  for (const why of ["ok","unloaded","short","oversize","outside"]) {
    const {core,a,b} = pair();
    const jobs = [], client = createPulmuClient(msg => jobs.push(msg));
    const cycle = [[a.rva,2],[why === "outside" ? image.size : b.rva,3]];
    client.enqueue({image,rvas:[a.rva,b.rva],cycles:[cycle],reason:"profile"});
    client.enqueue(b);
    client.install(core);
    assert.ok(!jobs.some(m => m.kind === "pulmuTrace"));
    if (why === "unloaded") {
      client.enqueue({forget:image});
      client.enqueue(b);
    }
    client.enqueue({...a,span:why === "short" ? 1 : why === "oversize" ? 4096 : a.span});
    client.install(core);
    const traces = jobs.filter(m => m.kind === "pulmuTrace");
    assert.equal(traces.length,why === "ok" ? 1 : 0,why);
    if (traces.length) {
      assert.equal(traces[0].replay,true);
      assert.deepEqual(traces[0].members.map(m => m.pc),[a.pc,b.pc]);
    }
  }
});

test("storage unavailable leaves the compilation path usable", async () => {
  const profiles = createPulmuProfiles();
  assert.deepEqual(await profiles.load("missing"), {rvas:[],cycles:[]});
  assert.equal(await profiles.learn("missing", 16), false);
  assert.equal(await profiles.lookup("missing", 16, "tier1"), undefined);
  assert.equal(await profiles.save({}), false);
});

test("prefetch overlaps startup and coalesces concurrent reads without hiding new samples", () => {
  const sent = [], seen = [];
  const background = {postMessage(msg) { sent.push(msg); }};
  const compiler = createPulmuCompiler(() => background);
  const read = () => compiler({kind:"pulmuRead", key:image.key}, result => seen.push(result.rvas));
  compiler.prefetch(image.key);
  read();
  assert.equal(sent.length, 1);
  background.onmessage({data:{id:sent[0].id, rvas:[0x10f0]}});
  read();
  assert.deepEqual(seen, [[0x10f0],[0x10f0]]);
  compiler({kind:"pulmuLearn", key:image.key, rva:0x2000}, () => {});
  read();
  assert.equal(sent.length, 3);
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
    return compiler({kind:"pulmuCompile", key:image.key, bytes:new Uint8Array([9,1,2,3,4]),
      reason:"profile", rva, offset:2, ...options}, receive);
  }
  function reply(index, changes) {
    const {worker, msg} = sent[index];
    worker.onmessage({data:{id:msg.id, module, tier:msg.tier ?? "tier1", span:3, prefix:1, metrics:{}, ...changes}});
  }
  return {workers,sent,results,compile,reply,compiler};
}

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

test("a busy baseline can reclaim work while an additional compiler is starting", () => {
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
  const {compilation,pool,learned}=target.pulmuStats();
  assert.equal(learned,0);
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
  compile(1,{}); // in memory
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

test("open continuations participate in trace job identity", () => {
  const {compile,reply,sent,results} = workerPool();
  for (const end of [undefined,0n,42n,42n]) compile(23,{kind:"pulmuTrace",end});
  reply(0);
  assert.equal(sent.length,3);
  reply(1);
  reply(2);
  assert.equal(results.length,4);
  assert.equal(results.at(-1).cache,"joined");
});

test("an import jump cannot join a cyclic trace over identical source", () => {
  const {compile,reply,sent} = workerPool(1);
  for (const forward of [false,true,true]) compile(23,{kind:"pulmuTrace",forward});
  reply(0);
  assert.equal(sent.length,2);
  reply(1);
});

test("Tier 2 snapshots with distinct layout votes do not share generated code", () => {
  const {compile,reply,sent,results} = workerPool(1);
  const first = {length:3,delta:22};
  const second = {length:2,delta:22};
  for (const layout of [first,second,first]) compile(23,{tier:"tier2",layout});
  reply(0,{layout:first});
  assert.equal(sent.length,2);
  reply(1,{layout:second});
  assert.equal(results[1].cache,"joined");
  compile(23,{tier:"tier2",layout:first});
  assert.equal(results.at(-1).cache,"memory");
  assert.deepEqual(results.at(-1).layout,first);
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
  // New mappings and different unwind ranges may still match every
  // guarded byte. A short prefix, mutation or tier change must miss.
  compile(123, {pc:0x3000n, bytes:new Uint8Array([1,2,3]), offset:1});
  assert.equal(results.at(-1).cache, "memory");
  assert.equal(results.at(-1).module, module);
  compile(123, {offset:0});
  compile(123, {tier:"tier2"});
  compile(123, {bytes:new Uint8Array([9,9,2,3,4])});
  assert.equal(sent.length, 4);
  reply(2);
  assert.equal(sent.length, 5);
  assert.equal(results.length, 5);
});

test("collecting a shared module releases its checked source without evicting a newer version", () => {
  // Simulate both orders without depending on the host's GC schedule.
  const saved = [], removed = [];
  let pool, collect;
  const Registry = globalThis.FinalizationRegistry;
  try {
    globalThis.FinalizationRegistry = class {
      constructor(cleanup) { collect = cleanup; }
      register(_,entry) { saved.push(entry); }
      unregister(token) { removed.push(token); }
    };
    pool = workerPool(1);
  } finally {
    globalThis.FinalizationRegistry = Registry;
  }
  const {compile,reply,sent,results} = pool;
  compile(7);
  reply(0);
  const changed = {bytes:new Uint8Array([9,1,0,3,4])};
  compile(7,changed);
  const newer = new WebAssembly.Module(moduleBytes);
  reply(1,{module:newer});
  assert.equal(removed[0],saved[0].ref);
  collect(saved[0]);
  compile(7,changed);
  assert.equal(results.at(-1).module,newer);
  assert.equal(results.at(-1).cache,"memory");
  collect(saved[1]);
  compile(7,changed);
  assert.equal(sent.length,3);
});

test("only executed modules earn a disk artifact, and each module earns it once", () => {
  const {compiler,compile,reply,sent,results} = workerPool();
  compile(7);
  reply(0, {wasm:moduleBytes});
  assert.equal(results[0].wasm,undefined);
  assert.equal(sent.length,1);
  const message = {kind:"pulmuLearn",key:image.key,rva:7};
  for (let i=0; i<2; ++i) compiler(message, () => {}, results[0].module);
  assert.deepEqual([...sent[1].msg.artifact.source], [1,2,3]);
  assert.equal(sent[1].msg.artifact.wasm,moduleBytes);
  assert.equal(sent[2].msg.artifact,undefined);
});

test("a portable trace can share the native module and later store the full checked path once", () => {
  const {compiler,compile,reply,sent,results} = workerPool();
  const job = {kind:"pulmuTrace",tier:"trace",offset:0,end:64n};
  compile(7,job);
  reply(0,{wasm:moduleBytes,prefix:0,span:5});
  compile(7,job);
  assert.equal(results[1].cache,"memory");
  assert.equal(sent.length,1);
  const hint = {kind:"pulmuLearn",key:image.key,rva:7};
  for (let i=0;i<2;++i) compiler(hint,()=>{},undefined,results[1].module);
  assert.equal(sent[1].msg.artifact,undefined);
  assert.equal(sent[1].msg.traceArtifact.returnRva,64);
  assert.deepEqual([...sent[1].msg.traceArtifact.source],[9,1,2,3,4]);
  assert.equal(sent[2].msg.traceArtifact,undefined);
  compile(7,{...job,end:65n});
  compile(7,{...job,bytes:new Uint8Array([9,1,2,3,5])});
  assert.equal(sent.length,5);
});

test("equal-sized paths to different callees retain independent cache identities", () => {
  const {compile,reply,sent,results} = workerPool();
  function path(target,key) {
    const members = [{pc:7n,retired:1},{pc:target,retired:2}];
    compile(7,{kind:"pulmuTrace",tier:"trace",offset:0,members,images:[key]});
  }
  for (const [i,[target,key]] of [[23n,"a"],[29n,"a"],[23n,"b"]].entries()) {
    path(target,key);
    reply(i,{span:5,prefix:0,module:new WebAssembly.Module(moduleBytes)});
  }
  assert.equal(new Set(sent.map(s=>s.msg.variant)).size,3);
  path(23n,"a");
  assert.equal(results[3].cache,"memory");
  assert.equal(results[3].module,results[0].module);
  assert.notEqual(results[3].module,results[1].module);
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
  compile(14, {reason:"entry"}).cancel();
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

test("unmapping and process teardown cancel unneeded queued translations", () => {
  const {compiler,compile,reply,sent} = workerPool(1);
  compile(1);
  const w = {jitNotifications:new Int32Array(new SharedArrayBuffer(4)), postMessage() {}};
  const broker = createPulmuBroker(() => [w], compiler);
  for (const close of [false,true]) {
    broker(w, {kind:"pulmuImage", image});
    broker(w, dllRequest);
    if (close) broker.close();
    else broker(w, {kind:"pulmuForget", base:image.base});
  }
  reply(0);
  assert.deepEqual(sent.map(s => s.msg.kind),["pulmuCompile","pulmuRead"]);
});

test("long profiles can yield between addresses without losing work", () => {
  const requests = [];
  const client = createPulmuClient(msg => requests.push(msg.rva));
  const core = mapped();
  client.enqueue({image, rvas:[0x1000,0x10f0,0x2100], reason:"profile"});
  client.install(core, 0);
  assert.deepEqual(requests, [0x1000]);
  client.install(core, 0);
  assert.deepEqual(requests, [0x1000,0x10f0]);
  client.install(core);
  assert.deepEqual(requests, [0x1000,0x10f0,0x1ff0,0x2100]);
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

test("a verified Tier 2 hint supersedes a speculative startup job and a failed promotion leaves Tier 1 available", () => {
  const file = executable(), key = pulmuImageKey(file);
  const jobs = [], hints = {rvas:[image.entry,0x10f0],advanced:[image.entry,0x10f0]};
  let cancelled = 0;
  const compile = (msg, receive) => {
    if (msg.kind === "pulmuRead") return receive(hints);
    jobs.push({msg,receive});
    return {cancel:() => ++cancelled};
  };
  const prepared = preparePulmu(compile,file,key);
  assert.equal(cancelled,1);
  assert.deepEqual(jobs.map(j=>j.msg.tier),[undefined,"tier2","tier2"]);
  const messages = [];
  const worker = {jitNotifications:new Int32Array(new SharedArrayBuffer(4)),postMessage:msg=>messages.push(msg)};
  const update = createPulmuBroker(() => [worker],compile,undefined,prepared);
  update(worker,{kind:"pulmuImage",image:{...image,key}});
  update(worker,{...dllRequest,key,bytes:file.slice(512+0xf0,512+0xf3)});
  jobs[2].receive({});
  assert.equal(jobs[3].msg.tier,"tier2");
  jobs[3].receive({});
  assert.equal(jobs[4].msg.tier,"tier1");
  jobs[4].receive({module,span:3,tier:"tier1"});
  assert.equal(messages.at(-1).tier,"tier1");
});

test("startup compiles only executable file ranges and waits for a matching live request", () => {
  const file = executable(), key = pulmuImageKey(file);
  const jobs = [], installed = [], events = [];
  const profile = [0x1000,0x1ff0,0x23fc,0x2400,0x3000,-1,NaN,image.size];
  const compile = (msg, receive) => {
    if (msg.kind === "pulmuRead") return receive({rvas:profile});
    const copy = structuredClone(msg, {transfer:[msg.bytes.buffer]});
    jobs.push({msg:copy, receive});
  };
  const prepared = preparePulmu(compile, file, key);
  assert.deepEqual(jobs.map(({msg})=>[msg.rva,msg.offset,msg.bytes.length]),
    [[4096,0,4096],[0x1ff0,0xbf0,4096],[0x23fc,0x3fc,0x400]]);
  assert.deepEqual(jobs[0].msg.bytes.slice(0,6), file.slice(512,518));
  const worker = {jitNotifications:new Int32Array(new SharedArrayBuffer(4)),
    postMessage(msg) { if (msg.module) installed.push(msg); }};
  const broker = createPulmuBroker(() => [worker], compile, e => events.push(e), prepared);
  jobs[0].receive({span:6, module:"entry"});
  const base = 0x180000000n;
  broker(worker, {kind:"pulmuImage",image:{...image,base,key}});
  assert.equal(installed.length, 0);
  function submit(rva, bytes) {
    broker(worker,{kind:"pulmuCompile",key,rva,pc:base+BigInt(rva),bytes});
  }
  submit(0x1000,file.slice(512,518));
  submit(0x1ff0,new Uint8Array(16));
  assert.equal(installed.length, 1);
  jobs[1].receive({span:4,module:"profile"});
  assert.deepEqual(installed.map(r=>[r.module,r.pc]), [["entry",base+0x1000n],["profile",base+0x1ff0n]]);
  assert.deepEqual(events.map(e=>e.startup),["ready","pending"]);
  assert.equal(jobs.length, 3);
});

test("startup aligns a backward branch by entry PC and checks both ends of its span", () => {
  const file = executable(), rva = 0x1004, key = pulmuImageKey(file);
  for (const kind of ["match", "prefix changed", "short prefix", "short tail"]) {
    const jobs = [], results = [];
    const prepared = preparePulmu((msg, receive) => {
      if (msg.kind === "pulmuRead") return receive({rvas:[rva]});
      jobs.push({msg, receive});
    }, file, key);
    prepared.mapped();
    assert.equal(jobs[1].msg.offset, 4);
    jobs[1].receive({module:"early", span:4, prefix:2});
    const offset = kind === "short prefix" ? 1 : 3;
    const bytes = file.slice(516 - offset, kind === "short tail" ? 517 : 518);
    if (kind === "prefix changed") bytes[offset - 2] ^= 1;
    if (kind === "match") bytes[0] ^= 1; // outside the covered span
    prepared.compile({kind:"pulmuCompile", key, rva, offset, bytes}, r => results.push(r));
    if (kind === "match") {
      assert.equal(jobs.length, 2);
      assert.equal(results[0].module, "early");
    } else {
      assert.equal(results.length, 0, kind);
      assert.equal(jobs[2].msg.bytes, bytes);
      assert.equal(jobs[2].msg.offset, offset);
    }
  }
});

test("relocations, shorter unwind ranges and unsuccessful startup jobs use the mapped bytes", () => {
  const file = executable(), key = pulmuImageKey(file);
  for (const kind of ["relocated","shortened","empty","other image"]) {
    const jobs = [], results = [];
    const prepared = preparePulmu((msg,receive) => {
      if (msg.kind === "pulmuRead") return receive({rvas:[]});
      jobs.push({msg,receive});
    },file,key);
    prepared.mapped();
    const bytes = file.slice(512,kind === "shortened" ? 517 : 518);
    if (kind === "relocated") bytes[1] = 43;
    prepared.compile({kind:"pulmuCompile",key:kind === "other image" ? "other" : key,
      rva:image.entry,bytes}, r => results.push(r));
    jobs[0].receive(kind === "empty" ? {} : {module:"early",span:6});
    assert.equal(results.length,0,kind);
    assert.equal(jobs.length,2,kind);
    assert.equal(jobs[1].msg.bytes,bytes);
    jobs[1].receive({module:"mapped",span:bytes.length});
    assert.equal(results[0].module,"mapped");
  }
});

test("a late profile never restarts speculative work after the PE is mapped", () => {
  const file = executable(), key = pulmuImageKey(file);
  let read;
  const tasks = [];
  const prepared = preparePulmu((msg,receive) => {
    if (msg.kind === "pulmuRead") read = receive;
    else tasks.push(msg.rva);
  },file,key);
  prepared.mapped();
  read({rvas:[0x1ff0]});
  assert.deepEqual(tasks,[image.entry]);
});
