// SPDX-License-Identifier: MIT

///|
priv struct ReducedAngle {
  hi : UInt64
  lo : UInt64
  quadrant : Int32
  below : Bool
}

///|
/// Use the high product by 2/pi only to propose a multiple. Verify it
/// against the same pi as the 224-bit series. Inputs in this exponent
/// range are exactly representable with 128 fractional bits.
fn reduce_angle(sig : UInt64, exp : Int32) -> ReducedAngle? {
  guard exp >= -46 && exp < 63 else { return None }
  let (whole, top, tail, q) = if exp < 0 {
    let shift = -1 - exp
    let h = sig >> shift
    let l = if shift == 0 { 0UL } else { sig << (64 - shift) }
    (0UL, h, l, (h >= 0xc90fdaa22168c234UL).to_uint64())
  } else {
    let shift = 63 - exp
    let { hi, .. } = product(sig, 0xa2f9836e4e441529UL)
    let q = (hi + (1UL << (shift - 1))) >> shift
    (sig >> shift, sig << (exp + 1), 0UL, q)
  }
  if q == 0UL {
    guard whole == 0UL && top >= 2UL && top < 0xc90fdaa22168c234UL else {
      return None
    }
    return Some({ hi: top, lo: tail, quadrant: 0, below: false, })
  }
  // Truncate half pi at 192 fractional bits before multiplying by
  // q < 2^63. Dropping the low product word adds less than one more
  // unit of 2^-128, giving a total error strictly below two units.
  let { hi: carry, .. } = product(q, 0x52049c1114cf98e8UL)
  let { hi: a, lo: b, } = product(q, 0x898cc51701b839a2UL)
  let { hi: c, lo: d, } = product(q, 0x921fb54442d18469UL)
  let low = b + carry
  let high = d + a + (low < b).to_uint64()
  let integer = q + c + (high < d).to_uint64()
  let l = tail - low
  let h = top - high - (tail < low).to_uint64()
  let signed = whole -
    integer -
    (top < high || (top == high && tail < low)).to_uint64()
  let below = signed == 0xffffffffffffffffUL
  guard signed == 0UL || below else { return None }
  let (hi, lo) = if below {
    (0UL - h - (l != 0UL).to_uint64(), 0UL - l)
  } else {
    (h, l)
  }
  // The high word of pi/4 is followed by 0xc4c6... . Excluding
  // endpoint bins proves the sign and the nearest quadrant even
  // for a bad proposal. Two high units also ensure t^2/2 is nonzero.
  guard hi >= 2UL && hi < 0xc90fdaa22168c234UL else { return None }
  Some({ hi, lo, quadrant: q.to_int() & 3, below, })
}

///|
/// Evaluate just the requested series on [0, pi/4]. Measure errors
/// against sincos in units of 2^-128. Squaring the reduced angle adds
/// less than 3 units of multiplication error to less than 4 from the
/// input. Including the reference truncation leaves an error below 8.
/// The first cosine term thus has error below 6, the first sine term
/// below 2. Subsequent terms have error at most (6+8+3)/6 + 1 plus
/// the 224-bit truncation, again below 6. Both series vanish by 64!
/// (>2^224), so 32 terms fit well inside fraction_round's radius.
fn angle_series(t : ReducedAngle, cosine : Bool) -> WordPair {
  let { hi: sh, lo: sl, } = fraction_product(t.hi, t.lo, t.hi, t.lo)
  let mut ph = if cosine { sh >> 1 } else { t.hi }
  let mut pl = if cosine { (sh << 63) | (sl >> 1) } else { t.lo }
  // Form 1 - t^2/2 with a two-word modular subtraction.
  let mut h = if cosine { 0UL - ph - (pl != 0UL).to_uint64() } else { ph }
  let mut l = if cosine { 0UL - pl } else { pl }
  let start = if cosine { 4UL } else { 3UL }
  for n = start; (ph | pl) != 0UL; n = n + 2UL {
    let square = fraction_product(ph, pl, sh, sl)
    let term = fraction_divide(square.hi, square.lo, n * (n - 1UL))
    ph = term.hi
    pl = term.lo
    if (n & 2UL) == 0UL {
      l += pl
      h += ph + (l < pl).to_uint64()
    } else {
      h -= ph + (l < pl).to_uint64()
      l -= pl
    }
  }
  { hi: h, lo: l, }
}

///|
fn angle_result(
  desc : Int32,
  sig : UInt64,
  se : UInt64,
  ctrl : UInt64,
) -> (UInt64, UInt64) {
  guard (desc == SIN || desc == COS) &&
    sig >= TOP &&
    reduce_angle(sig, (se.to_int() & 32767) - 16383) is Some(t) else {
    return (0UL, 0UL)
  }
  let k = t.quadrant
  let odd = (k & 1) != 0
  let neg = if desc == SIN {
    (((se & 32768UL) != 0UL) != (k >= 2)) != (t.below && !odd)
  } else {
    (k == 1 || k == 2) != (t.below && odd)
  }
  let v = angle_series(t, (desc == COS) != odd)
  fraction_round(ctrl, neg, 0, v.hi, v.lo)
}

///|
/// The live x87 emitter passes ST(0) twice. Preserve both operands
/// for any other descriptor and for exceptional or uncertain cases.
pub fn x87_trig(
  desc : Int32,
  x : UInt64,
  xh : UInt64,
  y : UInt64,
  yh : UInt64,
  ctrl : UInt64,
) -> (UInt64, UInt64, Int32) {
  let { lo, hi, route, } = x87_trig_result(desc, x, xh, y, yh, ctrl)
  (lo, hi, route)
}

///|
pub fn x87_trig_result(
  desc : Int32,
  x : UInt64,
  xh : UInt64,
  y : UInt64,
  yh : UInt64,
  ctrl : UInt64,
) -> X87Result {
  if x == y && xh == yh {
    let (lo, hi) = angle_result(desc, x, xh, ctrl)
    if lo != 0UL {
      return X87Result::new(lo, hi, 4)
    }
  }
  x87_result(desc, x, xh, y, yh, ctrl)
}
