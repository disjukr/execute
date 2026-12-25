// SPDX-License-Identifier: MIT
// Build-only differential execution. Each module sees private scratch
// memory, no OS services and no guest or host files. Authority to use a
// package still comes from the build manifest and exact mapped bytes.
import { Compiler, VERSIONED_LOCKS } from "../../pulmu/runtime/compiler.mjs";
import { bindEngine, keepPage } from "../../pulmu/runtime/engine.mjs";
import { PageSpace, READ, WRITE } from "../../pulmu/runtime/paged.mjs";
import { PC, STOP, LOCK, LOCK_MASK, MXCSR, FCW, FTW, FRAME_BYTES, writeFlags } from "../../pulmu/runtime/flat.mjs";

export function createPulmuAotVerifier(module, maximum) {
  const memory = new WebAssembly.Memory({address:"i64",shared:true,initial:1n,maximum});
  const space = new PageSpace(module,memory);
  const env = {memory,page:space.page};
  const live = bindEngine(Compiler.execution(module), env, {shared:VERSIONED_LOCKS});
  const frame = new BigUint64Array(memory.buffer,0,FRAME_BYTES/8);
  const data = Buffer.from(memory.buffer,4096,8192);
  const saved = Buffer.alloc(data.length);
  const seen = new BigUint64Array(frame.length);
  const initial = new BigUint64Array(frame.length);
  initial[LOCK] = 1024n;
  initial[LOCK_MASK] = 960n;
  initial[MXCSR] = 0x1f80n;
  initial[FCW] = 0x37fn;
  initial[FTW] = 0xffffn;
  initial[4] = 0x20001800n;
  writeFlags(initial,0x202n);
  space.map(0x20000000n,4096n,READ|WRITE);
  space.map(0x20001000n,8192n,READ|WRITE);
  // A nonzero placement, different from the compilation origin, catches
  // addresses accidentally frozen into the generated Wasm.
  return function verify(wasm, bytes, starts, longMode, label) {
    const base = longMode ? 0x180018000n : 0x68018000n;
    const run = new WebAssembly.Instance(new WebAssembly.Module(wasm),{env}).exports.f;
    live.clearPages();
    keepPage(live,bytes,base,space.epoch(),longMode);
    function check(offset,budget) {
      const pc = base + BigInt(offset);
      function mismatch(reason) {
        throw Error("Pulmu AOT mismatch in "+label+" at +0x"+offset.toString(16)+" ("+budget+" steps), "+reason);
      }
      initial[PC] = pc;
      frame.set(initial);
      data.fill(0);
      let retired = BigInt.asUintN(64,run(0n,base,0n,0n,budget));
      if (frame[STOP]===24n || frame[STOP]===25n || frame[STOP]===26n) {
        if (retired>=budget) mismatch("empty deoptimization");
        retired += live.runPage(budget-retired,frame[STOP]===24n ? -1 : -2,false);
      }
      if (retired>budget || (!retired && frame[STOP]<=1n)) mismatch("invalid retirement");
      seen.set(frame);
      data.copy(saved);
      frame.set(initial);
      data.fill(0);
      // A return to the dispatcher may stop before the reference budget.
      // In that case execute precisely up to its committed boundary.
      const steps = live.runPage(seen[STOP]===1n ? retired : budget,0,false);
      if (steps!==retired) mismatch("retired "+retired+" vs "+steps);
      if (seen[STOP]===1n && frame[STOP]===0n) seen[STOP]=0n;
      for (let i=0;i<frame.length;++i)
        if (seen[i]!==frame[i]) mismatch("slot "+i+" = "+seen[i]+" vs "+frame[i]);
      if (!data.equals(saved)) mismatch("memory");
    }
    for (const offset of starts) check(offset,1n);
    initial[1]=0x20000100n;
    initial[2]=0x20000200n;
    initial[8]=19n;
    initial[9]=0x20000300n;
    for (const offset of starts) check(offset,23n);
    initial[1]=initial[2]=initial[8]=initial[9]=0n;
    return starts.length;
  };
}
