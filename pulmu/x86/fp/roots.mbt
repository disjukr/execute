// SPDX-License-Identifier: MIT

///|
/// Generate the leading bit and 63 fraction bits. Compare the remainder
/// against half the divisor without overflowing a doubled remainder.
fn divide(f : Format, x : Value, y : Value) -> (Value, Int32) {
  let neg = x.neg != y.neg
  if (x.exp == SPECIAL && y.exp == SPECIAL) || (x.exp == ZERO && y.exp == ZERO) {
    return (indefinite(), INVALID)
  }
  if x.exp == SPECIAL {
    return (infinity(neg), 0)
  }
  if y.exp == SPECIAL || x.exp == ZERO {
    return (zero(neg), 0)
  }
  if y.exp == ZERO {
    return (infinity(neg), DIV_ZERO)
  }
  let d = y.sig
  let small = x.sig < d
  let e = x.exp - y.exp - (if small { 1 } else { 0 })
  let mut r = if small { (x.sig << 1) - d } else { x.sig - d }
  let mut q = 1UL
  for _ in 0..<63 {
    let ok = r >= d - r
    r = r << 1
    if ok {
      r = r - d
    }
    q = (q << 1) | ok.to_uint64()
  }
  let tail = if r == 0UL {
    0UL
  } else if r < d - r {
    1UL
  } else if r == d - r {
    TOP
  } else {
    TOP + 1UL
  }
  rounded(f, neg, e, q, tail)
}

///|
/// Base-four digit recurrence. The final remainder may need a 65th bit.
/// For an integer radicand a nonzero remainder cannot be an exact tie.
fn root(f : Format, x : Value) -> (Value, Int32) {
  if x.exp == ZERO {
    return (x, 0)
  }
  if x.neg {
    return (indefinite(), INVALID)
  }
  if x.exp == SPECIAL {
    return (x, 0)
  }
  let odd = (x.exp & 1) != 0
  let mut hi = if odd { x.sig } else { x.sig >> 1 }
  let mut lo = if odd { 0UL } else { x.sig << 63 }
  let mut q = 0UL
  let mut r = 0UL
  let mut high = 0UL
  for _ in 0..<64 {
    high = r >> 62
    r = (r << 2) | (hi >> 62)
    hi = (hi << 2) | (lo >> 62)
    lo = lo << 2
    let upper = q >> 62
    let trial = (q << 2) | 1UL
    q = q << 1
    if high > upper || (high == upper && r >= trial) {
      high = high - upper - (r < trial).to_uint64()
      r = r - trial
      q = q | 1UL
    }
  }
  let tail = if high != 0UL || r > q {
    TOP + 1UL
  } else if r == 0UL {
    0UL
  } else {
    1UL
  }
  rounded(f, false, x.exp >> 1, q, tail)
}
