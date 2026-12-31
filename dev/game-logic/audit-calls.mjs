// SPDX-License-Identifier: MIT
// Compare a caller, one x87 leaf and the same two-instruction consumer.
// The adaptive ABI is selected from that direct group. Passing a group
// here does not imply that the live promotion policy nominated the PC.
import assert from "node:assert/strict";
import {createHash} from "node:crypto";
import {readFileSync,writeFileSync} from "node:fs";
import {buildPulmuCompiler} from "../../pulmu/runtime/js/build.mjs";
import {benchCalls} from "../../pulmu/bench/direct-calls.mjs";
import {calculation} from "../../pulmu/bench/calculation.mjs";
import {assemble,directMemory} from "../../pulmu/bench/cycle.mjs";
import {disassemble} from "../../pulmu/bench/costs.mjs";
import {sameState} from "../../pulmu/bench/replay.mjs";

const mode=process.argv.includes("--shared")?"shared":"exclusive";
const checkpoints=process.argv.includes("--checkpoints");
const bytes=process.argv.includes("--cached")?readFileSync("build/wasm-compare/compiler.wasm"):buildPulmuCompiler();
const module=new WebAssembly.Module(bytes);
const sha=b=>createHash("sha256").update(b).digest("hex");
const prefix="build/a01-calls-"+mode;
const timing={rounds:31,warmup:384,repeats:128};
const timed=["groupCurrent","groupAdaptive"];
const report={mode,compiler:sha(bytes),v8:process.versions.v8,timing,timed,entries:[]};

// Observe only the handoff to the original wrapper. Reassemble a
// separate copy after timing so no instrumentation enters the ratio.
function fallbacks(image,{part,windows,callGroup:{origin}}) {
  const lines=disassemble(image);
  const entry=lines.findIndex(s=>s.startsWith("(func $f "));
  const handoff=lines.findLastIndex(s=>s.startsWith("return_call $f"));
  assert(entry>0 && handoff>entry,"missing checked call entry");
  lines.splice(handoff,0,"(global.set $fallback (i32.add (global.get $fallback) (i32.const 1)))");
  lines.splice(entry,0,'(global $fallback (export "fallback") (mut i32) (i32.const 0))');
  const data=directMemory(module,part,false,mode);
  const api=new WebAssembly.Instance(new WebAssembly.Module(assemble(lines.join("\n"))),{env:data.env}).exports;
  function pass() {
    const before=api.fallback.value;
    for(const window of windows) {
      data.reset(window);
      const run=()=>api.f(0n,origin,data.epoch,0n,window.budget);
      const retired=data.scope?data.scope(run):run();
      sameState({retired,frame:data.frame,pages:data.pages},window.expected,"adaptive handoff");
    }
    return api.fallback.value-before;
  }
  return {windows:windows.length,cold:pass(),warm:pass()};
}

for(const [name,segment,sites] of [
  ["bounds","a01-diag15-b/segments/022",{caller:0x569a20n,target:0x9b73d0n,consumer:0x569a92n,
    shareWith:0x9cec52n,shareReturn:0x9cec60n}],
  ["overlap","a01-pair190tr/segments/030",{caller:0x9c079dn,target:0x569980n,consumer:0x9c07afn}],
]) {
  const input=readFileSync("build/tiers/"+segment+".json");
  const options={...sites,mode,prepared:true,abi:"adaptive",control:calculation(name)};
  let adaptive;
  const result=benchCalls(module,JSON.parse(input),{...options,...timing,timed,
    save(key,body){if(key==="groupAdaptive")adaptive=body;}});
  writeFileSync(prefix+"-"+name+".wasm",adaptive);
  const variants=result.results.filter(r=>timed.includes(r.name));
  assert.equal(variants.length,timed.length);
  assert.equal(sha(adaptive),variants.find(v=>v.name==="groupAdaptive").hash);
  for(const row of variants)assert(row.prepared?.ratio.median>0);
  const verified=benchCalls(module,JSON.parse(input),{...options,cuts:checkpoints,
    inspect:ctx=>fallbacks(adaptive,ctx)});
  result.inspection=verified.inspection;
  for(const row of variants) {
    const check=verified.results.find(t=>t.name===row.name);
    assert.equal(check.hash,row.hash);
    if(checkpoints) {
      assert.equal(check.cuts.count,row.metrics.retired);
      row.cuts=check.cuts;
    }
  }
  report.entries.push({name,segment,sha256:sha(input),...result});
  for(const row of variants)console.log(name,mode,row.name,
    "body",row.prepared.ratio.median.toFixed(3),"MAD",row.prepared.ratio.mad.toFixed(3),
    "dispatch",row.ratio.median.toFixed(3),...(checkpoints?["cuts",row.cuts.count]:[]));
}
writeFileSync(prefix+".json",JSON.stringify(report,null,2)+"\n");
