// SPDX-License-Identifier: MIT

///|
/// Shift the concatenation right, retaining whether any discarded bit
/// was nonzero in the low bit. Never ask a host shift to shift by 64.
fn shift(hi : UInt64, lo : UInt64, n : Int32) -> WordPair {
  if n <= 0 {
    return { hi, lo, }
  }
  if n >= 128 {
    return { hi: 0UL, lo: ((hi | lo) != 0UL).to_uint64(), }
  }
  if n >= 64 {
    if n == 64 {
      return { hi: 0UL, lo: hi | (lo != 0UL).to_uint64(), }
    }
    {
      hi: 0UL,
      lo: (hi >> (n - 64)) | (((hi << (128 - n)) | lo) != 0UL).to_uint64(),
    }
  } else {
    let sticky = (lo << (64 - n) != 0UL).to_uint64()
    { hi: hi >> n, lo: (hi << (64 - n)) | (lo >> n) | sticky, }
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
) -> Evaluated {
  let min = 1 - f.limit
  // For unmasked x87 register exceptions, wrap the exponent by
  // 3 * 2^13. Keep the full significand until precision rounding.
  // A masked result would have lost these bits in the gradual shift.
  let wrap = e < min && (f.traps & UNDERFLOW) != 0
  let tiny = e < min && !wrap
  let mut exp = if wrap { e + 24576 } else if tiny { min } else { e }
  let { hi, lo, } = if tiny { shift(h, l, min - e) } else { { hi: h, lo: l, } }
  let cut = 64 - f.precision
  let { hi: bits, lo: lost, } = shift(hi, lo, cut)
  let inc = up(f.mode, neg, lost, (bits & 1UL) != 0UL)
  let mut sig = (bits + inc.to_uint64()) << cut
  if sig == 0UL && inc {
    sig = TOP
    exp += 1
  }
  let mut flags = if wrap { UNDERFLOW } else { 0 }
  if exp > f.limit && (f.traps & OVERFLOW) != 0 {
    exp -= 24576
    flags = flags | OVERFLOW
  } else if exp > f.limit {
    let inf = f.mode == 0 || (f.mode == 1 && neg) || (f.mode == 2 && !neg)
    if inf {
      return Evaluated::new(infinity(neg), OVERFLOW | INEXACT | INCREMENT)
    }
    return Evaluated::new(
      { neg, exp: f.limit, sig: 0xffffffffffffffffUL << cut, },
      OVERFLOW | INEXACT,
    )
  }
  if inc {
    flags = flags | INCREMENT
  }
  if lost != 0UL {
    flags = flags | INEXACT
    if tiny {
      // Detect tininess after precision rounding with an unrestricted
      // exponent. Gradual underflow uses a coarser spacing, so
      // a result packed as the smallest normal can still signal UE.
      if sig < TOP {
        flags = flags | UNDERFLOW
      } else {
        let { hi: full, lo: tail, } = shift(h, l, cut)
        if e < min - 1 ||
          full != 0xffffffffffffffffUL >> cut ||
          !up(f.mode, neg, tail, true) {
          flags = flags | UNDERFLOW
        }
      }
    }
  }
  Evaluated::new(normalized(neg, exp, sig), flags)
}

///|
fn convert(f : Format, v : Value) -> Evaluated {
  if v.exp == ZERO || v.exp == SPECIAL {
    return Evaluated::new(v, 0)
  }
  rounded(f, v.neg, v.exp, v.sig, 0UL)
}
