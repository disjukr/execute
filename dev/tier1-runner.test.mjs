// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import test from "node:test";
import {launch} from "./tier1-runner.mjs";

// Keep these checks independent of wall time and the compiler's warmup.
// An executed repair has its own row. A displaced entry may have no calls.
function measure(tier,entries,overrides={}) {
  const sum=selected=>selected.reduce((total,e)=>total+e.retired,0n);
  const stats={final:true,entries,installed:2,calls:BigInt(entries.length),
    retired:sum(entries),tier3Retired:sum(entries.filter(e=>e.tier==="tier3")),
    tier4Retired:sum(entries.filter(e=>e.tier==="tier4")),
    repairs:0n,misses:0n,builtinCalls:0n,...overrides};
  async function run(_module,_pe,_log,{execution,timing,jit}) {
    execution.attach({threadInstructionCharge:()=>stats.retired+7n});
    timing.resume();
    jit.traceCpu(stats);
    return 42;
  }
  return launch({run,tier},null,{},true,false);
}

const code={tier:"tier3",calls:1n,retired:336n};
const split={tier:"tier1",cache:"repair",calls:1n,retired:17998971n};

test("fixed Tier 3 charges a split repair separately and rejects unrelated baselines",async()=>{
  const report=await measure(3,[code,split],{repairs:1n});
  assert.equal(report.tier3Retired,336);
  assert.equal(report.repairRetired,17998971);
  assert.equal(report.retired,17999307);
  await assert.rejects(measure(3,[code,split]),/without a recorded/);
  await assert.rejects(measure(3,[code,split,{tier:"tier1",retired:0n,calls:1n}],{repairs:1n}),
    /Unexpected translation tier/);
  await assert.rejects(measure(3,[code,split],{repairs:1n,tier3Retired:17999307n}),
    /Tier 3 retirement/);
});

test("INT3 and service thunks are both host calls but only thunks count as precompiled",async()=>{
  const host=[{tier:"tier1",cache:"host",calls:1n,retired:99952n},
    {tier:"tier4",cache:"host",calls:1n,retired:41n}];
  for (const tier of [1,3]) {
    const entries=[{...code,tier:"tier"+tier},...host];
    const report=await measure(tier,entries);
    assert.equal(report.hostRetired,99993);
    assert.equal(report.retired,336);
    assert.equal(report.outsideJit,100000);
    assert.equal(report.calls,1);
    await assert.rejects(measure(tier,[...entries,{tier:"tier4",calls:1n,retired:1n}]),
      /Unexpected DLL pack/);
  }
});
