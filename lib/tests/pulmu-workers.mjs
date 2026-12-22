import assert from "node:assert/strict";
import test from "node:test";
import { createPulmuClient, pulmuRange } from "../pulmu/client.js";
import { createPulmuBroker } from "../pulmu/broker.js";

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
  const update = createPulmuBroker(() => workers.values(), (msg, receive) => compiled.push(receive));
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
