import assert from "node:assert/strict";
import { runInNewContext } from "node:vm";

export function checkServerWorker(read) {
  let now=30,wall=1000,elapsed=15,delay=12,scheduled=0;
  const timers=new Map(),polls=[];
  const {createTimeoutPoller}=runInNewContext([
    read("assets/process-services.js"),read("assets/server-worker.js"),
    "({createTimeoutPoller})",
  ].join("\n"),{
    importScripts(){},
    Date:{now:()=>wall},
    performance:{now:()=>now},
    setTimeout(callback,ms) {
      const id=++scheduled;
      timers.set(id,{callback,at:now+ms});
      return id;
    },
    clearTimeout(id) { assert.ok(timers.delete(id)); },
  });
  const poll=createTimeoutPoller({pollTimeouts(absolute,relative) {
    polls.push([absolute,relative]);
    return delay;
  }},()=>elapsed);
  function fire(id) {
    const {callback,at}=timers.get(id);
    timers.delete(id);
    now=at;
    callback();
  }

  poll();
  // Even if the browser timer can be reused, both clocks must reach the
  // kernel. A wall clock adjustment need not advance the relative clock.
  now+=2;
  wall-=200;
  delay=10;
  poll();
  delay=15;
  elapsed+=0.125;
  poll();
  assert.equal(scheduled,1);
  assert.deepEqual(polls,[
    [116444736010000000n,150000n],
    [116444736008000000n,150000n],
    [116444736008000000n,151250n],
  ]);
  delay=3;
  poll();
  assert.deepEqual([...timers.keys()],[2]);
  assert.equal(timers.get(2).at,35);
  delay=7;
  fire(2);
  assert.equal(timers.get(3).at,42);
  delay=0;
  poll();
  poll();
  assert.deepEqual([...timers.keys()],[4]);
  assert.equal(timers.get(4).at,35);
  delay=-1;
  fire(4);
  assert.equal(timers.size,0);
  delay=12;
  poll();
  assert.equal(timers.size,1);
  delay=-1;
  poll();
  poll();
  assert.equal(timers.size,0);
}
