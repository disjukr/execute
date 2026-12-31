// SPDX-License-Identifier: MIT

///|
/// One radix-2^32 digit of (r * 2^32 + next) / d, where r < d.
/// A normalized d makes the leading-word estimate at most two too
/// large. Each correction compares the exact low product. Once the
/// partial remainder spans two words, no further correction is needed.
#inline
fn quotient_word(r : UInt64, next : UInt64, d : UInt64) -> UInt64 {
  let high = d >> 32
  let low = d & 0xffffffffUL
  let estimate = r / high
  let mut digit = if estimate >> 32 != 0UL { 0xffffffffUL } else { estimate }
  let mut rest = r - digit * high
  while rest >> 32 == 0UL && digit * low > ((rest << 32) | next) {
    digit -= 1UL
    rest += high
  }
  digit
}

///|
/// Emit only scalar arithmetic. Both intermediate remainders are
/// smaller than the divisor, so unsigned modular subtraction gives
/// the entire result even though the scaled dividend is wider.
#inline
fn quotient_significand(x : UInt64, d : UInt64) -> UInt64 {
  let small = x < d
  let r = if small { x } else { x >> 1 }
  let next = if small { 0UL } else { (x & 1UL) << 31 }
  let hi = quotient_word(r, next, d)
  let rem = ((r << 32) | next) - hi * d
  (hi << 32) | quotient_word(rem, 0UL, d)
}

///|
#inline
fn quotient_remainder(x : UInt64, d : UInt64, q : UInt64) -> UInt64 {
  (if x < d { 0UL } else { x << 63 }) - q * d
}

///|
/// Generate the leading bit and 63 fraction bits. Compare the remainder
/// against half the divisor without overflowing a doubled remainder.
fn divide(f : Format, x : Value, y : Value) -> Evaluated {
  let neg = x.neg != y.neg
  if (x.exp == SPECIAL && y.exp == SPECIAL) || (x.exp == ZERO && y.exp == ZERO) {
    return Evaluated::new(indefinite(), INVALID)
  }
  if x.exp == SPECIAL {
    return Evaluated::new(infinity(neg), 0)
  }
  if y.exp == SPECIAL || x.exp == ZERO {
    return Evaluated::new(zero(neg), 0)
  }
  if y.exp == ZERO {
    return Evaluated::new(infinity(neg), DIV_ZERO)
  }
  let d = y.sig
  let small = x.sig < d
  let e = x.exp - y.exp - (if small { 1 } else { 0 })
  let q = quotient_significand(x.sig, d)
  let r = quotient_remainder(x.sig, d, q)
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
/// M is sig shifted by 63 or 64. Its upper word lies in [2^62, 2^64).
/// The binary64 root of that word supplies only an estimate. Compute
/// the exact upper half of floor(sqrt(M)) with integer comparisons.
#inline
fn root_parts(sig : UInt64, odd : Bool) -> WordPair {
  let hi = if odd { sig } else { sig >> 1 }
  let lo = if odd { 0UL } else { sig << 63 }
  let mut h = hi.to_double().sqrt().to_uint64()
  if h >> 32 != 0UL || h * h > hi {
    h -= 1UL
  } else if h < 0xffffffffUL && (h + 1UL) * (h + 1UL) <= hi {
    h += 1UL
  }
  // Write the root as h*B + l, B=2^32. Subtract (h*B)^2 and
  // divide by 2*h*B. Omitting l*l increases the estimate by at
  // most one because 2*h*B >= B^2. The low 33 bits of M are zero.
  let numerator = ((hi - h * h) << 31) | (lo >> 33)
  let estimate = numerator / h
  let l = if estimate >> 32 != 0UL { 0xffffffffUL } else { estimate }
  let q = (h << 32) | l
  let rest = numerator - h * l
  let upper = rest >> 31
  let lower = rest << 33
  let square = l * l
  if upper == 0UL && lower < square {
    // q is one too large. The corrected remainder is 2*q-1-deficit.
    // It is positive because deficit < B^2 and q > B^2/2.
    let deficit = square - lower
    return { hi: q - 1UL, lo: if deficit < q { TOP + 1UL } else { 1UL }, }
  }
  // (q + 1/2)^2 is never an integer. Distinguish an exact result,
  // a remainder below that threshold, and one above it.
  let high = upper - (lower < square).to_uint64()
  let r = lower - square
  let tail = if high != 0UL || r > q {
    TOP + 1UL
  } else {
    (r != 0UL).to_uint64()
  }
  { hi: q, lo: tail, }
}

///|
fn root(f : Format, x : Value) -> Evaluated {
  if x.exp == ZERO {
    return Evaluated::new(x, 0)
  }
  if x.neg {
    return Evaluated::new(indefinite(), INVALID)
  }
  if x.exp == SPECIAL {
    return Evaluated::new(x, 0)
  }
  let odd = (x.exp & 1) != 0
  let { hi: q, lo: tail, } = root_parts(x.sig, odd)
  rounded(f, false, x.exp >> 1, q, tail)
}
