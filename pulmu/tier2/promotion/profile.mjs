// SPDX-License-Identifier: MIT
// A promotion profile contains local block offsets and up to two
// observed targets per instruction, encoded as 1:12:12 bits. An x87
// control or rejection hint contains a bounded count and offset. Never
// accept a sweep marker, an absolute address or another page's PC.
export function validPulmuHints(hints) {
  return hints.length>0 && hints.length<=3*4096 && hints.every(n=>
    Number.isInteger(n) && ((n>=0 && n<4096) || (n>=0x1000000 && n<0x2000000) ||
      (n>=0x4000000 && n<0x4040000)));
}

// Read the optional baseline summary only once a CPU nominates a
// promotion. Each word belongs to a published PC on this exact page.
// The high bit is reserved for local guard or split failures. Hints
// may save analysis, but never justify an access or a control transfer.
export function promotionProfile(page,entries,history) {
  const rows=new Map(),seen=new Set();
  let costMs=0;
  for (const root of entries) {
    const body=page.entries.get(root);
    if (body?.tier!==1 || seen.has(body)) continue;
    seen.add(body);
    if (Number.isFinite(body.compileMs) && body.compileMs>0) costMs+=body.compileMs;
    if (!(body.module instanceof WebAssembly.Module)) continue;
    const [section,duplicate]=WebAssembly.Module.customSections(body.module,"pulmu:advice");
    if (duplicate || !section || section.byteLength<5 || section.byteLength>513 || section.byteLength%4!==1)
      continue;
    const input=new DataView(section);
    if (input.getUint8(0)!==1) continue;
    for (let i=1;i<section.byteLength && rows.size<128;i+=4) {
      const word=input.getUint32(i,true),pc=word&4095;
      if (!((word>>>12)&255) || ((word>>>24)&15)>8 || word>>>31 || rows.has(pc)) continue;
      const failed=page.failures?.has(pc) || history.blocked(page,pc);
      // On rollback a sibling root may still own this original
      // baseline while the failed PC points at the shared upgrade.
      if (page.entries.get(pc)!==body && !(failed && body.starts.includes(pc))) continue;
      rows.set(pc,failed ? word|0x80000000 : word);
    }
  }
  return {costMs,advice:rows.size ? Uint32Array.from(rows.values()) : undefined};
}

// Prefer actual Tier 1 transfers for this promotion. Such votes neither
// add roots nor survive in the on-disk history. A static summary must
// agree with each boundary on this page and still belong to the same
// baseline. Keep Tier 0 indirect predictions when only visits were counted.
export function promotionWeights(prior,measured,advice) {
  if (!measured.size || !advice) return prior;
  const rows=new Map();
  for (const row of prior ?? []) rows.set(Number(row&4095n),row);
  for (const word of advice) {
    const pc=word&4095, row=measured.get(pc);
    if (!row || word>>>31 || Number((row>>26n)&255n)!==((word>>>12)&255)) continue;
    const old=rows.get(pc);
    if (!old && rows.size>=128) continue;
    if (old && ((old^row)&(255n<<26n))===0n) {
      const visits=Number((row>>12n)&16383n)+Number((old>>12n)&16383n);
      const bias=(row>>49n)>=8n ? row : old;
      rows.set(pc,(row&4095n) | BigInt(Math.min(16383,visits))<<12n |
        (old & (511n<<26n)) | (bias>>35n)<<35n);
    } else rows.set(pc,row);
  }
  return rows.size ? BigUint64Array.from(rows.values()) : undefined;
}
