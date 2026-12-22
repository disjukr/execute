// SPDX-License-Identifier: GPL-2.0-or-later
// Build-only direct call inlining. Both bodies come from one linked PE,
// so the displacement is independent of its eventual load address.
import { compilePulmuTrace } from "./compile.js";

function snapshot({fn,source}) {
  const header = Buffer.alloc(16);
  header.writeBigUInt64LE(BigInt(fn.rva));
  header.writeUInt16LE(fn.instructions,10);
  header.writeUInt32LE(source.length,12);
  return Buffer.concat([header,source]);
}

export function* pulmuCallPairs(compiler, entries) {
  const targets = new Map(entries.map(entry => [entry.fn.rva,entry]));
  for (const caller of entries) {
    const {fn} = caller;
    if (fn.blocks !== 1 || fn.calls.length !== 1 || caller.body.inline) continue;
    const [[site,destination]] = fn.calls;
    const callee = targets.get(destination);
    if (!callee?.fn.returns) continue;
    const end = fn.rva + fn.span;
    // A short straight-line pair fits in one SSA block. For other
    // callees preserve the CFG, its polls, and every possible exit.
    if (site+5 !== end || (destination < end && destination+callee.fn.span > fn.rva) ||
        fn.span+callee.fn.span+32 > 4096) continue;
    const branching = callee.fn.blocks !== 1 || fn.instructions+callee.fn.instructions > 64;
    const bytes = Buffer.concat([snapshot(caller),snapshot(callee)]);
    const wasm = branching ? compilePulmuTrace(compiler,bytes,undefined,{direct:true}) :
      compilePulmuTrace(compiler,bytes,BigInt(end),{packaged:true});
    if (wasm) yield {caller,callee,wasm,branching};
  }
}
