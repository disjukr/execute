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
/// Intel SDM Vol. 1 §8.3.8 gives a 66-bit approximation to pi for
/// FSIN, FCOS, FSINCOS and FPTAN. The residual is observable both
/// near multiples of pi/2 and for large inputs. FPATAN uses pi.
let trig_half_pi : @bigint.BigInt = 0x3243f6a8885a308d3N << (FRACTION - 65)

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
  if x.exp < -68 {
    // For these nonzero inputs the x87 approximation returns x or
    // +1 under every rounding mode, with PE set and C1 clear. A
    // subnormal sine or tangent still raises UE and may wrap.
    if op == COS {
      return Evaluated::new(normalized(false, 63, 1UL), INEXACT)
    }
    if x.exp < 1 - f.limit {
      return Evaluated::new(convert(f, x).value, INEXACT | UNDERFLOW)
    }
    return Evaluated::new(x, INEXACT)
  }
  let sig = @bigint.BigInt::from_uint64(x.sig) << (FRACTION - 63)
  let z = if x.exp < 0 { sig >> -x.exp } else { sig << x.exp }
  let half = trig_half_pi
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
