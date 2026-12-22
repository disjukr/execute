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
    if (!callee || callee.fn.blocks !== 1 || callee.fn.returns !== 1) continue;
    const end = fn.rva + fn.span;
    // Only a final CALL rel32 and a complete leaf can be fused without
    // guessing a branch. Longer pairs would need a poll between bodies.
    if (site+5 !== end || (destination < end && destination+callee.fn.span > fn.rva) ||
        fn.instructions+callee.fn.instructions > 64 || fn.span+callee.fn.span+32 > 4096) continue;
    const bytes = Buffer.concat([snapshot(caller),snapshot(callee)]);
    const wasm = compilePulmuTrace(compiler,bytes,BigInt(end),{packaged:true});
    if (wasm) yield {caller,callee,wasm};
  }
}
