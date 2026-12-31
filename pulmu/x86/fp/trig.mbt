// SPDX-License-Identifier: MIT

///|
/// Simultaneous series in [0, pi/4]. Every term is non-negative and
/// decreases in magnitude, so termination follows from fixed precision.
fn sincos(t : @bigint.BigInt) -> (@bigint.BigInt, @bigint.BigInt) {
  let square = (t * t) >> FRACTION
  let mut u = t
  let mut v = 1N << FRACTION
  let mut sine = u
  let mut cosine = v
  for i = 2; !v.is_zero(); i = i + 2 {
    u = ((u * square) >> FRACTION) / @bigint.BigInt::from_int(i * (i + 1))
    v = ((v * square) >> FRACTION) / @bigint.BigInt::from_int(i * (i - 1))
    if (i & 2) == 0 {
      sine = sine + u
      cosine = cosine + v
    } else {
      sine = sine - u
      cosine = cosine - v
    }
  }
  (sine, cosine)
}

///|
fn trig(f : Format, op : Int32, x : Value) -> Evaluated {
  if x.exp == SPECIAL {
    return Evaluated::new(indefinite(), INVALID)
  }
  if x.exp == ZERO {
    return Evaluated::new(
      if op == COS {
        normalized(false, 63, 1UL)
      } else {
        x
      },
      0,
    )
  }
  if x.exp >= 63 {
    return Evaluated::new(x, 1024)
  }
  let sig = @bigint.BigInt::from_uint64(x.sig) << (FRACTION - 63)
  if x.exp < -80 {
    // Retain the direction of the first omitted Taylor term even
    // when the normal rounding mode cannot distinguish it from zero.
    if op == COS {
      return round_fixed(f, false, (1N << FRACTION) - 1N)
    }
    return round_fixed(
      f,
      x.neg,
      if op == SIN {
        sig - 1N
      } else {
        sig + 1N
      },
      exponent=x.exp,
    )
  }
  let z = if x.exp < 0 { sig >> -x.exp } else { sig << x.exp }
  let half = pi >> 1
  let q = (z + (half >> 1)) / half
  let base = q * half
  let below = z < base
  let (u, v) = sincos(if below { base - z } else { z - base })
  let k = q.to_uint64().to_int() & 3
  let (s, c) = if (k & 1) == 0 { (u, v) } else { (v, u) }
  let sn = (x.neg != (k >= 2)) != (below && (k & 1) == 0)
  let cn = (k == 1 || k == 2) != (below && (k & 1) != 0)
  match op {
    SIN => round_fixed(f, sn, s)
    COS => round_fixed(f, cn, c)
    _ => round_fixed(f, sn != cn, (s << FRACTION) / c)
  }
}
