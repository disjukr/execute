import assert from "node:assert/strict";
import { runInNewContext } from "node:vm";
import { amd64DeferredLibraries } from "../browser/amd64-libraries.js";

export async function checkServerWorker(read) {
  // A viewer can be disposed during importScripts. A live caller must still
  // receive the original failure when a dependency is genuinely unavailable.
  for (const name of ["server-worker", "process-worker"]) {
    const events=[];
    const failure=new DOMException("process-services.js unavailable","NetworkError");
    const start=runInNewContext(read("assets/"+name+".js")+"\nonmessage",{
      importScripts() { throw failure; },
      postMessage(message) { events.push({...message}); },
      close() { events.push("closed"); },
    });
    assert.deepEqual(events,[]);
    await start({data:{}});
    assert.deepEqual(events,name==="server-worker"
      ? [{kind:"root",error:String(failure)},{kind:"drained"}]
      : [{kind:"exit",code:0xc0000142,error:String(failure)},"closed"]);
  }
  let now=30,wall=1000,elapsed=15,delay=12,scheduled=0;
  const timers=new Map(),polls=[];
  const {createTimeoutPoller,createDrawReader,libraryKey}=runInNewContext([
    read("assets/process-services.js"),read("assets/server-worker.js"),
    "({createTimeoutPoller,createDrawReader,libraryKey})",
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
  const system = "C:\\Windows\\System32\\";
  for (const name of amd64DeferredLibraries) {
    const full = system + name.toUpperCase();
    const bareOnly = name === "icu.dll" || name === "atl.dll";
    assert.equal(libraryKey(name.toUpperCase(), false, false), name);
    assert.equal(libraryKey(full, false, false), bareOnly ? full.toLowerCase() : name);
    assert.equal(libraryKey(full, false, true), name);
    assert.equal(libraryKey(full, true, true), full.toLowerCase());
    assert.ok(read("assets/" + name).length, name);
  }
  for (const path of ["D:\\Apps\\DSOUND.DLL", system + "drivers\\oleacc.dll", system + "other.dll"])
    assert.equal(libraryKey(path, false, false), path.toLowerCase());
  assert.equal(libraryKey(system + "DWrite.dll", false, false), "dwrite.dll");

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

  // The shared slot is supplied by another thread. Never render from it
  // directly or overwrite the snapshot while a previous request owns it.
  const slot=new SharedArrayBuffer(12+1904);
  const draw=createDrawReader(slot);
  const words=new Uint32Array(slot,0,3);
  const payload=new Uint8Array(slot,12);
  words.set([7,0x10034,1904]);
  payload.fill(12);
  const first=draw(false);
  assert.deepEqual([first.command,first.resource,first.hwnd,first.bytes.length],[23,7,0x10034,1904]);
  assert.notEqual(first.bytes.buffer,slot);
  payload.fill(23);
  words[0]=8;
  assert.equal(draw(true),undefined);
  assert.equal(first.resource,7);
  assert.ok(first.bytes.every(b=>b===12));
  for (const length of [0,1807,1809,1903,1905,0xffffffff]) {
    words[2]=length;
    assert.equal(draw(false),undefined);
  }
  words[2]=1808;
  const second=draw(false);
  assert.equal(second.bytes.buffer.byteLength,1808);
  assert.ok(second.bytes.every(b=>b===23));
  words[2]=1904;
  const next=draw(false);
  assert.equal(next.resource,8);
  assert.equal(next.bytes.buffer,first.bytes.buffer);
  assert.ok(next.bytes.every(b=>b===23));
}
