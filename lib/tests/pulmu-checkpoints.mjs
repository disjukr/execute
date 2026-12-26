// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { createHash } from "node:crypto";

// SHA-256 of the observable CPU states at the original test boundaries.
// Captured with the pinned 81da182 reference interpreter. The live and
// offline checks must match the same digest, including intermediate PCs,
// empty slices, defined flags and visible stores in execution order.
const expected = {
  "locking": [28,"374c449a97101c53d146aca72b19dba5026826e90370c8e4d994b48d8d1accb5"],
  "pulmu": [9,"eaffe9a42ea3a4bf14ad9bf4c507332ea99788bd28e0b9780320a93ae5f5f439"],
  "pulmu-cycle": [9,"e5286ec0ab49f3c7535b1246b5f0203c4772aa1613dab6e3edea49e283ad929a"],
  "pulmu-hot": [9,"44522ea3bfdc5460c76e51fa957666aca26e0c8dcab0ba1acc20f295a5adcb77"],
  "pulmu-inline": [9,"c8f64cb70089506e9449b40863864a54f102dda3ab76aaf32f49f46145c1891d"],
  "pulmu-dispatch": [9,"0fbe6111cd987f758d8071fd574ea51197e47d47de8015cc899ff06deb9ad22d"],
  "pulmu-vary": [9,"0c08fa819795e36bfee47649f877da91836a9902321500c6a177571cf1cf96ff"],
  "pulmu-retarget": [9,"32d6b109650fb1978ae40c200f784c750f1b682321cd2e688d79c2a516160123"],
  "pulmu-pages": [9,"f7c33608ad5aa13ad812ce33872bc24cb46303e2ea5766db2f1c09d58b0988f5"],
  "pulmu-guards": [9,"3efc260fd5dcedb1c50269a76fac51c143736fd11e565e76fd0caf04c948f0e0"],
  "conversions": [132,"3b78536d86131f832ed77010ab9808ed6b1d658526771d543c4923bd324bd043"],
  "mmx": [18,"c71d20014ef14fcd689f48cd737251d976120d22f3ed29f4f7c5729c17d7f890"],
  "floating": [512,"f1f86f0fbc6f338dd5282c562dc9483b1520aeeecffaa548ac1c2b6aabb11ff8"],
  "bits": [192,"7140edd3bdae2f3f6f3e772bce403cdd3deee0ff0dd17a953328ef4e16a791b3"],
  "vector": [2148,"cc8943604b7a6eafdea3876d44a98dfd6694fe41554202e769abd670cebb8b12"],
  "services": [3,"3941d588e74e22ebc04729ec975669bdab82310889820e1824d184901f37ecde"],
  "shifts": [600,"1237ad8acc9bc3aed7b0a32504dd9f718952ad5e8701c3089dadd3eba516f231"],
  "width": [630,"e8c975b3fbae9030eebe7f79ca6b497328c290bda8c8c3c75fb97fab43189f33"],
  "carries": [572,"0a182fcea4a842a0d105652902f1aef37224c2f1a6c66ad1c2cc81a0f87ef279"],
  "seeded": [864,"f13260be8a4d512aa7bb9e733b0f90d031081358d0516630f8bbf0440a991ebd"],
  "pulmu-end": [1,"a25e63d25c558ad0b797d4bb0e8b6ae4236cfa0a2fc31eb8d8b8d9b75ae25131"],
  "pulmu-cycle-end": [1,"f90dbe332d665eb1aad647e6339c3b4b17ffff62b486133bb160ec8235d0aad4"],
  "pulmu-hot-end": [1,"0f313127377af8e2626fe859d22ab080a505f731b1a2ac9c14c2a84f904c1470"],
  "pulmu-inline-end": [1,"7635a7b57d3cd2d9f836cdb7dbd1bbd11fa4afc95f56ffee1911fbc64c3bc82f"],
  "pulmu-dispatch-end": [1,"1a25c02fe6130bc47591e4b066f1dc4842865c69b815e7d98e9410cad54fce14"],
  "pulmu-vary-end": [1,"ec03953da739aa94c9d951cdb0128884a2bb38698ae5c0a2f59cd76ccdf89e42"],
  "pulmu-retarget-end": [1,"7d4569ff0c539c0f5791412951c09b1ce05c7a1491a478904c71e016272ef7b6"],
  "pulmu-pages-end": [1,"b003f4f8ee0fd9f5207ad9f1dbb817a1464f7caf5010b06dcc778cc3d1412b2e"],
  "pulmu-guards-end": [1,"037a4f8244fff1a6aa347fb2e4275e5fd2de2a40686d36c823daaeef752f9c58"],
};

export function checkpoints(t, name) {
  const hash = createHash("sha256");
  const word = Buffer.alloc(8);
  let count = 0;
  t.after(() => {
    const result = [count, hash.digest("hex")];
    assert.deepEqual(result, expected[name], "CPU checkpoints for " + name);
  });
  function words(...values) {
    for (const value of values) {
      word.writeBigUInt64LE(BigInt.asUintN(64, value));
      hash.update(word);
    }
    ++count;
  }
  function state({regs, xmm, pages}) {
    hash.update(regs.subarray(0,18));
    words(regs[19],regs[20]);
    for (let i=0; i<64; i+=4) hash.update(xmm.subarray(i,i+2));
    for (const page of pages) hash.update(page);
  }
  function bytes(data) {
    hash.update(data);
    ++count;
  }
  return {words,state,bytes};
}
