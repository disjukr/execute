import assert from "node:assert/strict";
import test from "node:test";
import { createPulmuClient, pulmuRange } from "../pulmu/client.js";
import { createPulmuBroker, createPulmuCompiler } from "../pulmu/broker.js";
import { pulmuImageKey } from "../browser/pe.js";
import { createPulmuProfiles } from "../pulmu/profile.js";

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

test("selection reads a relocated snapshot within one executable page", () => {
  const requests = [];
  const core = mapped();
  const bytes = new Uint8Array(core.memory.buffer);
  const client = createPulmuClient(msg => requests.push(msg));
  client.image(core, image);
  assert.equal(requests[0].kind, "pulmuImage");
  assert.equal(requests[1].reason, "entry");
  bytes[0x1ff0] = 42;
  client.enqueue({image, rvas:[0x1ff5,0x1ff5,0x6000], reason:"hot"});
  client.install(core);
  bytes[0x1ff0] = 43;
  assert.equal(requests.length, 4);
  assert.equal(requests[2].reason, "pdata");
  assert.equal(requests[2].bytes.length, 16);
  assert.equal(requests[2].bytes[0], 42);
  assert.equal(requests[3].bytes.length, 11);
  assert.equal(requests[3].pc, image.base + 0x1ff5n);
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
  update(a, {kind:"pulmuImage", image});
  const block = {slot:5, generation:2n};
  update(b, {kind:"jitRequest", ...block});
  update(a, {kind:"jitCompile", pc, ...block});
  for (const worker of [a,b]) {
    assert.deepEqual(worker.messages.shift().rvas, [0x10f0]);
    update(worker, {kind:"pulmuCompile", pc, key:image.key});
  }
  assert.equal(compiled.length, 1);
  workers.delete(a);
  compiled[0]({module:"compiled", span:17});
  assert.equal(a.messages.length, 0);
  assert.equal(b.messages.shift().module, "compiled");
  assert.equal(b.jitNotifications[0], 2);
  update(c, {kind:"jitRequest", ...block});
  assert.equal(c.messages.shift().module, "compiled");
  const d = create();
  update(c, {kind:"jitRetire", ...block});
  update(d, {kind:"jitRequest", ...block});
  update(d, {kind:"jitCompile", ...block, generation:1n, pc});
  assert.equal(d.messages.length, 0);
});

test("a late invalidation cannot evict a replacement at the same PC", () => {
  const messages = [];
  const w = {jitNotifications:new Int32Array(new SharedArrayBuffer(4)), postMessage(msg) { messages.push(msg); }};
  let versions = 0;
  const update = createPulmuBroker(() => [w], (_, done) => done({span:4, module:++versions}));
  const candidate = {kind:"pulmuCompile", pc, key:"one"};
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
  assert.deepEqual(writes, [{kind:"pulmuLearn", key:image.key, rva:0x10f0}]);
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

test("storage unavailable leaves the compilation path usable", async () => {
  const profiles = createPulmuProfiles();
  assert.deepEqual(await profiles.load("missing"), []);
  assert.equal(await profiles.learn("missing", 16), false);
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

test("profile keys reject truncated PE headers and distinguish executable section changes", () => {
  const file = new Uint8Array(1024), pe = new DataView(file.buffer);
  pe.setUint16(0, 0x5a4d, true);
  pe.setUint32(60, 64, true);
  pe.setUint32(64, 0x4550, true);
  pe.setUint16(68, 0x8664, true);
  pe.setUint16(70, 1, true);
  pe.setUint16(84, 112, true);
  pe.setUint16(88, 0x20b, true);
  pe.setUint32(216, 128, true);
  pe.setUint32(220, 512, true);
  pe.setUint32(236, 0x20000000, true);
  for (let i = 0; i < 240; ++i) assert.equal(pulmuImageKey(file.subarray(0,i)), null);
  const key = pulmuImageKey(file);
  assert.ok(key);
  file[512] ^= 1;
  assert.notEqual(pulmuImageKey(file), key);
});
