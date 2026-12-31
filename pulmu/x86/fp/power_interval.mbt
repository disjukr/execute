// SPDX-License-Identifier: MIT

///|
/// Nonnegative fractions in [0, 1), with the binary point above
/// two 64-bit words. Return a lower bound. In units of 2^-128 the
/// discarded low halves of the two cross products and the entire
/// low-low product each contribute less than one.
#inline
fn fraction_product(a : UInt64, b : UInt64, c : UInt64, d : UInt64) -> WordPair {
  let { hi, lo, } = product(a, c)
  let { hi: x, .. } = product(a, d)
  let { hi: y, .. } = product(b, c)
  let part = lo + x
  let last = part + y
  { hi: hi + (part < lo).to_uint64() + (last < part).to_uint64(), lo: last, }
}

///|
/// Divide by a small positive series index. Each remaining digit has
/// room for the entire remainder of the preceding division.
#inline
fn fraction_divide(hi : UInt64, lo : UInt64, d : UInt64) -> WordPair {
  if hi == 0UL {
    return { hi: 0UL, lo: lo / d, }
  }
  let top = hi / d
  let mid = ((hi - top * d) << 32) | (lo >> 32)
  let next = mid / d
  let last = ((mid - next * d) << 32) | (lo & 0xffffffffUL)
  { hi: top, lo: (next << 32) | (last / d), }
}

///|
/// The reference uses 224 fractional bits. Use this shorter interval
/// only if every value in it has the very same leading 64 bits and
/// lies strictly on the same side of the halfway point. This proves
/// both rounding and C1 for all four modes, including carry to a new
/// exponent. round_fixed sets the sticky bit even on an exact grid
/// point. The endpoints here exclude that case as well.
///
/// An unnormalized zero high word, cancellation, gradual underflow
/// or proximity to a boundary asks the original series to decide.
/// A normal finite result can never have zero significand.
fn fraction_round(
  ctrl : UInt64,
  neg : Bool,
  exponent : Int32,
  hi : UInt64,
  lo : UInt64,
) -> (UInt64, UInt64) {
  let shift = hi.clz()
  let e = exponent - 1 - shift
  guard shift <= 46 && e >= -16382 && e < 16383 else { return (0UL, 0UL) }
  let tail = lo << shift
  let distance = tail & (TOP - 1UL)
  // 16384 units before normalization cover the power and trig
  // series bounds, including the 224-bit reference's tail.
  let radius = 16384UL << shift
  guard distance > radius && distance < TOP - radius else { return (0UL, 0UL) }
  let head = if shift == 0 { hi } else { (hi << shift) | (lo >> (64 - shift)) }
  let f = format(EXT, ctrl.to_int(), false)
  let { value, flags, } = rounded(
    { ..f, precision: 64, },
    neg,
    e,
    head,
    tail | 1UL,
  )
  let { lo: sig, hi: se, } = extended(value)
  (sig, se | (flags.to_uint64() << 16))
}

///|
/// log2(m) for m in (1, 2) using 2 * atanh((m-1)/(m+1)) / ln(2).
/// Even significands let us form the complete 65-bit denominator
/// divided by two. The normalized divisor permits the same quotient
/// and remainder routines used for extended division.
///
/// In units of 2^-128, z has error <1 and its square <4. With z < 1/3
/// the next odd power's error is at most prev/9 + 4/3 + 3 < 6.
/// The power decreases at least ninefold, so there are at most 42
/// terms. Division adds <1 per term. At zero the entire remaining
/// exact tail is bounded by 6/(1-1/9). Multiplication by 2/ln(2)
/// and the last truncation leave <1024 units of absolute error.
fn binary_log_fraction(sig : UInt64) -> (UInt64, UInt64) {
  let n = (sig - TOP) >> 1
  let d = (sig >> 1) + (TOP >> 1)
  let a = quotient_significand(n, d)
  let b = quotient_significand(quotient_remainder(n, d, a), d)
  let { hi: sh, lo: sl, } = fraction_product(a, b, a, b)
  let mut ph = a
  let mut pl = b
  let mut sum_h = a
  let mut sum_l = b
  for i = 3UL; (ph | pl) != 0UL; i = i + 2UL {
    let { hi: h, lo: l, } = fraction_product(ph, pl, sh, sl)
    ph = h
    pl = l
    let { hi: x, lo: y, } = fraction_divide(h, l, i)
    sum_l += y
    sum_h += x + (sum_l < y).to_uint64()
  }
  // floor(2^127 / ln(2)). Scaling by four is exact since log2(m) < 1.
  let { hi: h, lo: l, } = fraction_product(
    sum_h, sum_l, 0xb8aa3b295c17f0bbUL, 0xbe87fed0691d3e88UL,
  )
  ((h << 2) | (l >> 62), l << 2)
}

///|
/// y * (e + log2(m)). Scale by a power of two before adding the
/// integer part, then multiply by y.sig / 2^64. Both operations are
/// nonexpansive. The shift and product add <4 more units of error.
fn binary_log_product(y : Value, x : Value, ctrl : UInt64) -> (UInt64, UInt64) {
  let (a, b) = binary_log_fraction(x.sig)
  let integral = if x.exp < 0 { -x.exp } else { x.exp }
  let bits = 32 - integral.clz()
  let (h, l) = if bits == 0 {
    (a, b)
  } else {
    let base = integral.to_uint64() << (64 - bits)
    let dh = a >> bits
    let dl = (a << (64 - bits)) | (b >> bits)
    if x.exp < 0 {
      (base - dh - (dl != 0UL).to_uint64(), 0UL - dl)
    } else {
      (base + dh, dl)
    }
  }
  let { hi, lo, } = fraction_product(h, l, y.sig, 0UL)
  fraction_round(ctrl, y.neg != (x.exp < 0), y.exp + bits + 1, hi, lo)
}

///|
/// Magnitude of expm1(x * ln(2)) in the defined interval |x| < 1.
/// z has error <5 units. Every term after the first is divided by
/// at least two and z < 0.7, so its error is bounded by
/// (0.7 * prev + 5 + 3) / 2 + 1 < 8. Terms decrease at least
/// twofold. Even 128 terms and a tail of 16 total <1040 units.
/// All operations before the alternating subtraction round down.
/// Positive partial sums are strictly below 1. For negative x each
/// even term is smaller than the preceding odd term.
fn binary_exp2m1(x : Value, ctrl : UInt64) -> (UInt64, UInt64) {
  let { hi: h, lo: l, } = fraction_product(
    x.sig,
    0UL,
    0xb17217f7d1cf79abUL,
    0xc9e3b39803f2f6afUL,
  )
  let shift = -x.exp - 1
  let a = h >> shift
  let b = if shift == 0 { l } else { (h << (64 - shift)) | (l >> shift) }
  let mut th = a
  let mut tl = b
  let mut sum_h = a
  let mut sum_l = b
  for i = 2UL; (th | tl) != 0UL; i = i + 1UL {
    let { hi: ph, lo: pl, } = fraction_product(th, tl, a, b)
    let { hi: u, lo: v, } = fraction_divide(ph, pl, i)
    th = u
    tl = v
    if x.neg && (i & 1UL) == 0UL {
      sum_h -= u + (sum_l < v).to_uint64()
      sum_l -= v
    } else {
      sum_l += v
      sum_h += u + (sum_l < v).to_uint64()
    }
  }
  fraction_round(ctrl, x.neg, 0, sum_h, sum_l)
}

///|
/// Use only at the live arithmetic boundary. The interpreter and the
/// compiler's public arithmetic still evaluate the full 224-bit series.
/// Its truncation error obeys the same bounds in units of 2^-224
/// (fewer than 74 odd powers or 224 factorial terms, and at most two
/// extra units for the final log division). All special cases and
/// uncertain last bits go through that same arithmetic here too.
pub fn x87_power(
  desc : Int32,
  x : UInt64,
  xh : UInt64,
  y : UInt64,
  yh : UInt64,
  ctrl : UInt64,
) -> (UInt64, UInt64, Int32) {
  let { lo, hi, route, } = x87_power_result(desc, x, xh, y, yh, ctrl)
  (lo, hi, route)
}

///|
pub fn x87_power_result(
  desc : Int32,
  x : UInt64,
  xh : UInt64,
  y : UInt64,
  yh : UInt64,
  ctrl : UInt64,
) -> X87Result {
  if (desc == LOG || desc == EXP2M1) &&
    x >= TOP &&
    y >= TOP &&
    (xh & 32767UL) > 0UL &&
    (xh & 32767UL) < 32767UL &&
    (yh & 32767UL) > 0UL &&
    (yh & 32767UL) < 32767UL {
    let { value: a, .. } = decode(EXT, x, xh, false)
    let (lo, hi) = if desc == EXP2M1 && a.exp < 0 && a.exp >= -46 {
      binary_exp2m1(a, ctrl)
    } else if desc == LOG &&
      (yh & 32768UL) == 0UL &&
      y > TOP &&
      (y & 1UL) == 0UL {
      let { value: b, .. } = decode(EXT, y, yh, false)
      binary_log_product(a, b, ctrl)
    } else {
      (0UL, 0UL)
    }
    if lo != 0UL {
      return X87Result::new(lo, hi, 4)
    }
  }
  x87_result(desc, x, xh, y, yh, ctrl)
}
