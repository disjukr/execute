// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import {launch,sliceTimings} from "./tier1-runner.mjs";

test("process timings exclude setup and omit sparse middle samples",()=>{
  const slices=[{ms:20,charged:0},{ms:23,charged:150},{ms:25,charged:600},{ms:27,charged:850}];
  assert.deepEqual(sliceTimings(slices,1000,10,36),{
    charged:1000,setupMs:10,executionMs:16,totalMs:26,middleNs:4e6/700,
    slices:4,p95SliceMs:9,maxSliceMs:9,
  });
  assert.equal(sliceTimings(slices.slice(0,3),1000,10,36).middleNs,null);
});

// Keep these checks independent of wall time and the compiler's warmup.
// An executed repair has its own row. A displaced entry may have no calls.
function measure(tier,entries,overrides={}) {
  const sum=selected=>selected.reduce((total,e)=>total+e.retired,0n);
  const stats={final:true,entries,installed:2,calls:BigInt(entries.length),
    retired:sum(entries),tier2Retired:sum(entries.filter(e=>e.tier==="tier2")),
    precompiledRetired:sum(entries.filter(e=>e.tier==="aot")),
    repairs:0n,misses:0n,builtinCalls:0n,...overrides};
  async function run(_module,_pe,_log,{execution,timing,jit}) {
    execution.attach({threadInstructionCharge:()=>stats.retired+7n});
    timing.resume();
    jit.traceCpu(stats);
    return 42;
  }
  return launch({run,tier},null,{},true,false);
}

const code={tier:"tier2",calls:1n,retired:336n};
const split={tier:"tier1",cache:"repair",calls:1n,retired:17998971n};

test("fixed Tier 2 charges a split repair separately and rejects unrelated baselines",async()=>{
  const report=await measure(2,[code,split],{repairs:1n});
  assert.equal(report.tier2Retired,336);
  assert.equal(report.repairRetired,17998971);
  assert.equal(report.retired,17999307);
  await assert.rejects(measure(2,[code,split]),/without a recorded/);
  await assert.rejects(measure(2,[code,split,{tier:"tier1",retired:0n,calls:1n}],{repairs:1n}),
    /Unexpected translation tier/);
  await assert.rejects(measure(2,[code,split],{repairs:1n,tier2Retired:17999307n}),
    /Tier 2 retirement/);
});

test("INT3 and service thunks are both host calls but only thunks count as precompiled",async()=>{
  const host=[{tier:"tier1",cache:"host",calls:1n,retired:99952n},
    {tier:"aot",cache:"host",calls:1n,retired:41n}];
  for (const tier of [1,2]) {
    const entries=[{...code,tier:"tier"+tier},...host];
    const report=await measure(tier,entries);
    assert.equal(report.hostRetired,99993);
    assert.equal(report.retired,336);
    assert.equal(report.outsideJit,100000);
    assert.equal(report.calls,1);
    await assert.rejects(measure(tier,[...entries,{tier:"aot",calls:1n,retired:1n}]),
      /Unexpected DLL pack/);
  }
});
