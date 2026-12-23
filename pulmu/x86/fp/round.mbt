// SPDX-License-Identifier: MIT

///|
/// Shift the concatenation right, retaining whether any discarded bit
/// was nonzero in the low bit. Never ask a host shift to shift by 64.
fn shift(hi : UInt64, lo : UInt64, n : Int32) -> (UInt64, UInt64) {
  if n <= 0 {
    return (hi, lo)
  }
  if n >= 128 {
    return (0UL, ((hi | lo) != 0UL).to_uint64())
  }
  if n >= 64 {
    if n == 64 {
      return (0UL, hi | (lo != 0UL).to_uint64())
    }
    (0UL, (hi >> (n - 64)) | (((hi << (128 - n)) | lo) != 0UL).to_uint64())
  } else {
    let sticky = (lo << (64 - n) != 0UL).to_uint64()
    (hi >> n, (hi << (64 - n)) | (lo >> n) | sticky)
  }
}

///|
fn up(mode : Int32, neg : Bool, bits : UInt64, odd : Bool) -> Bool {
  match mode {
    0 => bits > TOP || (bits == TOP && odd)
    1 => neg && bits != 0UL
    2 => !neg && bits != 0UL
    _ => false
  }
}

///|
/// The tail is a left-justified fraction of one unit in the last place.
/// Round only once, including when the output is subnormal.
fn rounded(
  f : Format,
  neg : Bool,
  e : Int32,
  h : UInt64,
  l : UInt64,
) -> (Value, Int32) {
  let min = 1 - f.limit
  let tiny = e < min
  let mut exp = if tiny { min } else { e }
  let (hi, lo) = if tiny { shift(h, l, min - e) } else { (h, l) }
  let cut = 64 - f.precision
  let (bits, lost) = shift(hi, lo, cut)
  let inc = up(f.mode, neg, lost, (bits & 1UL) != 0UL)
  let mut sig = (bits + inc.to_uint64()) << cut
  if sig == 0UL && inc {
    sig = TOP
    exp += 1
  }
  if exp > f.limit {
    let inf = f.mode == 0 || (f.mode == 1 && neg) || (f.mode == 2 && !neg)
    if inf {
      return (infinity(neg), OVERFLOW | INEXACT | INCREMENT)
    }
    return (
      { neg, exp: f.limit, sig: 0xffffffffffffffffUL << cut, },
      OVERFLOW | INEXACT,
    )
  }
  let mut flags = if inc { INCREMENT } else { 0 }
  if lost != 0UL {
    flags = flags | INEXACT
    if tiny && sig < TOP {
      flags = flags | UNDERFLOW
    }
  }
  (normalized(neg, exp, sig), flags)
}

///|
fn convert(f : Format, v : Value) -> (Value, Int32) {
  if v.exp == ZERO || v.exp == SPECIAL {
    return (v, 0)
  }
  rounded(f, v.neg, v.exp, v.sig, 0UL)
}
