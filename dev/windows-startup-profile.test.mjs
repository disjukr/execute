// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { copyFile, mkdir, mkdtemp, readFile, rm } from "node:fs/promises";
import { tmpdir } from "node:os";
import { join } from "node:path";
import test from "node:test";
import { builtinGateLayout } from "../lib/process/builtins-pe.js";
import { instrumentWorkers, startupReport } from "./windows-startup-profile.mjs";

async function output(t) {
  const dir = await mkdtemp(join(tmpdir(), "execute-startup-"));
  t.after(() => rm(dir, { recursive: true, force: true }));
  return join(dir, "report.json");
}

test("timing mode requires no DevTools profiler", async t => {
  const path = await output(t);
  const report = startupReport("timing", "calculator");
  await report.attach(assert.fail, "worker", "guest");
  report.mark("start");
  report.mark("display");
  await report.save(assert.fail, assert.fail, path);
  const result = JSON.parse(await readFile(path, "utf8"));
  assert.equal(result.marks.start, 0);
  assert.ok(result.marks.display >= 0);
  assert.equal(result.cpu, undefined);
});

test("associate guest samples with a thread and exclude post-display work", async t => {
  const path = await output(t);
  const report = startupReport("profile", "notepad");
  const call = async method => method === "Profiler.stop" ? { profile: {
    nodes: [{ id: 1, callFrame: { url: "http://localhost/process.wasm?private", functionName: "wasm-function[7]" } }],
    samples: [1, 1], timeDeltas: [0, 100000000],
  } } : {};
  report.mark("start");
  await report.attach(call, "worker", "guest");
  const event = { tid: 25, time: performance.timeOrigin + performance.now() };
  report.record({ sessionId: "worker", params: {
    args: [{ value: "Execute startup" }, { value: JSON.stringify(event) }],
  } });
  report.mark("display");
  await report.save(call, async () => ({}), path);
  const result = JSON.parse(await readFile(path, "utf8"));
  assert.equal(result.workers[0].tid, 25);
  assert.equal(result.cpu[0].tid, 25);
  assert.deepEqual(result.cpu[0].wasm, { "process.wasm wasm-function[7]": 1 });
});

test("private profiling counts completed heap service returns separately from waits",async t=>{
  const folder=await output(t);
  const assets=join(folder,"execute-runtime");
  await mkdir(assets,{recursive:true});
  for (const name of ["process-worker.js","run.js","threads.js"])
    await copyFile(new URL("../lib/browser/"+name,import.meta.url),join(assets,name));
  const dest=join(folder,"profile");
  await instrumentWorkers(folder,dest);
  const worker=await readFile(join(dest,"execute-runtime","process-worker.js"),"utf8");
  const start=worker.indexOf("const profile=(");
  const end=worker.indexOf("const timing={ profile,",start);
  assert.ok(start>=0 && end>start);
  const events=[];
  const collector=new Function("data","totalActive","console",
    worker.slice(start,end)+"return profile;")({tid:7},0,{debug:(_,s)=>events.push(JSON.parse(s))});
  const gate=builtinGateLayout().gates.indexOf("HEAP_ALLOC");
  assert.ok(gate>=0);
  const pc=0x7ff000051003n+2n*BigInt(gate);
  collector.service(pc-1n);
  collector.service(pc);
  collector.service(0n);
  collector.flush(true);
  collector.flush(true);
  assert.deepEqual(events.at(-2).services,{HEAP_ALLOC:1});
  assert.deepEqual(events.at(-1).services,{});
  // An import failure closes the worker before the collector exists.
  // Only the normal exit may flush it.
  const messages=[];
  const run=new Function("importScripts","postMessage","close","let onmessage;\n"+worker+"\nreturn onmessage;")(
    ()=>{throw Error("test import failure");},m=>messages.push(m),()=>messages.push("closed"));
  await run({data:{}});
  assert.equal(messages[0].kind,"exit");
  assert.equal(messages[1],"closed");

  const state=new Int32Array(new SharedArrayBuffer(4));
  assert.equal(collector.networkWait(state,0,1,0),"not-equal");
  assert.equal(collector.networkWait(state,0,0,0),"timed-out");
  const source=await readFile(join(dest,"execute-runtime","threads.js"),"utf8");
  const Execution=new Function(source+"\nreturn ProcessExecution;")();
  const thread=new Execution(7,{profile:collector,pause:()=>false});
  thread.state=state;
  thread.wait(0,1);
  thread.wait(0,1,new Int32Array(new SharedArrayBuffer(4)));
  collector.flush(true);
  assert.deepEqual(Object.fromEntries(Object.entries(events.at(-1).calls).map(([k,[n]])=>[k,n])),
    {network:2,mapping:1,suspend:1});
});
