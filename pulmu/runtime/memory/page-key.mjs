// SPDX-License-Identifier: MIT
// Page keys only route messages. A module is reusable when both CPUs use
// the same ABI and the complete fetch window matches byte for byte.
export function pulmuPageKey(bytes, longMode, maximum, shared = true) {
  const words = new DataView(bytes.buffer, bytes.byteOffset, bytes.length);
  let hash = 0x811c9dc5;
  let i=0;
  for (;i+4<=bytes.length;i+=4) hash = Math.imul(hash ^ words.getUint32(i,true), 16777619);
  for (;i<bytes.length;++i) hash = Math.imul(hash ^ bytes[i], 16777619);
  return {hash:hash>>>0, key:[+longMode,+shared,maximum,bytes.length,hash>>>0].join("/")};
}

export function samePulmuPage(a,b) {
  if (!a || !b || a.length!==b.length) return false;
  for (let i=0;i<a.length;++i) if (a[i]!==b[i]) return false;
  return true;
}
