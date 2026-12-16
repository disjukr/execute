import assert from "node:assert/strict";
import { createSharedJitCache } from "../browser/shared-jit.js";

export async function checkSharedJit() {
  const live = new Set();
  function start() {
    const inbox = [];
    const worker = {
      jitNotifications:new Int32Array(new SharedArrayBuffer(4)),
      postMessage(msg) { inbox.push(msg); },
      receive(...expected) {
        assert.equal(Atomics.exchange(this.jitNotifications,0,0), expected.length);
        assert.deepEqual(inbox.splice(0), expected);
      },
    };
    live.add(worker);
    return worker;
  }

  const compiling = [];
  const update = createSharedJitCache(() => live, bytes => {
    const job = Promise.withResolvers();
    compiling.push({...job, bytes});
    return job.promise;
  });
  const publish = (worker, generation) =>
    update(worker, {kind:"jitCompile",slot:3,generation,bytes:[Number(generation)]});
  const request = (worker, generation) =>
    update(worker, {kind:"jitRequest",slot:3,generation});
  const retire = (worker, generation) =>
    update(worker, {kind:"jitRetire",slot:3,generation});
  const entry = (generation, module = null) => ({slot:3,generation,module});
  async function finish(generation, module) {
    const job = compiling.shift();
    assert.deepEqual(job.bytes, [Number(generation)]);
    job.resolve(module);
    await job.promise;
  }

  // Requests can overtake publication. A hit on another worker after
  // compilation must not compile again or interrupt an idle worker.
  const a = start(), b = start(), c = start(), idle = start();
  request(b,1n);
  publish(a,1n);
  request(a,1n);
  request(b,1n);
  publish(a,1n);
  assert.equal(compiling.length,1);
  await finish(1n,"first");
  a.receive(entry(1n,"first"));
  b.receive(entry(1n,"first"));
  c.receive();
  request(c,1n);
  request(c,1n);
  c.receive(entry(1n,"first"));

  // Reuse and retirement race with each other across workers. Only the
  // workers that received the old code should be asked to uninstall it.
  live.delete(b);
  const replacement = start();
  request(a,2n);
  retire(c,1n);
  publish(c,2n);
  a.receive(entry(1n));
  c.receive(entry(1n));
  b.receive();
  replacement.receive();
  publish(a,3n);
  request(replacement,3n);
  live.delete(a);
  await finish(2n,"stale");
  await finish(3n,"latest");
  a.receive();
  c.receive();
  replacement.receive(entry(3n,"latest"));
  retire(c,3n);
  replacement.receive(entry(3n));
  publish(c,3n);
  request(c,2n);
  c.receive();
  assert.equal(compiling.length,0);

  publish(c,4n);
  retire(c,4n);
  await finish(4n,"retired");
  c.receive();
  publish(c,5n);
  live.clear();
  await finish(5n,"expired");
  c.receive();
  idle.receive();
}
