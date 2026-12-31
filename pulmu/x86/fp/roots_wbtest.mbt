// SPDX-License-Identifier: MIT

///|
/// Bit-at-a-time division is independent of the leading-word estimate.
fn check_division(x : UInt64, d : UInt64) -> Unit raise {
  let mut r = if x < d { (x << 1) - d } else { x - d }
  let mut q = 1UL
  for _ in 0..<63 {
    let ok = r >= d - r
    r = r << 1
    if ok {
      r -= d
    }
    q = (q << 1) | ok.to_uint64()
  }
  let computed = quotient_significand(x, d)
  assert_eq(computed, q)
  assert_eq(quotient_remainder(x, d, computed), r)
}

///|
/// Check every digit, including the 65th bit of the remainder, without
/// floating point conversion or using the two-word product estimate.
fn check_root(sig : UInt64, odd : Bool) -> Unit raise {
  let mut hi = if odd { sig } else { sig >> 1 }
  let mut lo = if odd { 0UL } else { sig << 63 }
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
      r -= trial
      q = q | 1UL
    }
  }
  let tail = if high != 0UL || r > q {
    TOP + 1UL
  } else {
    (r != 0UL).to_uint64()
  }
  let parts = root_parts(sig, odd)
  assert_eq((parts.hi, parts.lo), (q, tail))
}

///|
test "normalized quotient digits and corrected square roots agree with bit recurrences" {
  let cases = [
    TOP,
    TOP + 1UL,
    TOP + 2UL,
    TOP + 0x7fffffffUL,
    TOP + 0xffffffffUL,
    TOP + 0x100000000UL,
    TOP + 0x100000001UL,
    0xaaaaaaaaaaaaaaaaUL,
    0xbfffffffffffffffUL,
    0xc000000000000000UL,
    0xfffffffdffffffffUL,
    0xfffffffe00000000UL,
    0xfffffffe00000001UL,
    0xfffffffe00000002UL,
    0xffffffff00000000UL,
    0xfffffffffffffffeUL,
    0xffffffffffffffffUL,
  ]
  for x in cases {
    for d in cases {
      check_division(x, d)
    }
    check_root(x, true)
    check_root(x, false)
  }
  let mut state = 35791UL
  fn next() -> UInt64 {
    state = state * 6364136223846793005UL + 1442695040888963407UL
    state | TOP
  }
  for _ in 0..<32768 {
    let x = next()
    let d = next()
    check_division(x, d)
    check_division(d - 1UL, d)
    check_root(x, true)
    check_root(x, false)
    let h = (d >> 32) | 0xc0000000UL
    let square = h * h
    for v in [square - 1UL, square, square + 1UL] {
      check_root(v, true)
    }
  }
}
