// SPDX-License-Identifier: MIT

///|
/// For sorted instruction starts, find all repeating layouts that
/// cover the entire range. At least three repetitions are needed to
/// check an affine immediate against more than its defining pair.
pub fn periods(pcs : Array[UInt64]) -> Array[Int32] {
  let n = pcs.length()
  let candidates = []
  for p = 1; p <= n / 3; p = p + 1 {
    if n % p != 0 {
      continue
    }
    let stride = pcs[p] - pcs[0]
    if stride == 0UL ||
      (stride & (stride - 1UL)) != 0UL ||
      pcs[n - p] - pcs[0] != (n / p - 1).to_uint64() * stride {
      continue
    }
    let mut i = p
    while i < n && pcs[i] - pcs[i - p] == stride {
      i += 1
    }
    if i == n {
      candidates.push(p)
    }
  }
  candidates
}
