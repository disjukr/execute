// SPDX-License-Identifier: MIT

///|
/// floor(2^224 * ln(2)), from 2 * atanh(1/3).
let ln2 : @bigint.BigInt = 0xb17217f7d1cf79abc9e3b39803f2f6af40f343267298b62d8a0d175bN

///|
/// Return log2 of a positive fixed-point input. Normalize before the
/// atanh expansion so its argument is always in [0,1/3).
fn log_fraction(x : @bigint.BigInt) -> @bigint.BigInt {
  let e = x.bit_length() - 1
  let unit = 1N << e
  let z = ((x - unit) << FRACTION) / (x + unit)
  let square = (z * z) >> FRACTION
  let mut power = z
  let mut total = z
  for i = 3; !power.is_zero(); i = i + 2 {
    power = (power * square) >> FRACTION
    total = total + power / @bigint.BigInt::from_int(i)
  }
  let fraction = (total << (FRACTION + 1)) / ln2
  if e >= FRACTION {
    fraction + (@bigint.BigInt::from_int(e - FRACTION) << FRACTION)
  } else {
    fraction - (@bigint.BigInt::from_int(FRACTION - e) << FRACTION)
  }
}

///|
/// Compute y*log2(x) or y*log2(1+x) and round once. In the small
/// log1p case keep the exponent separate to avoid cancellation.
fn log_product(f : Format, y : Value, x : Value, plus_one : Bool) -> Evaluated {
  if x.exp == ZERO {
    if plus_one {
      return multiply(f, y, x)
    }
    if y.exp == ZERO {
      return Evaluated::new(indefinite(), INVALID)
    }
    return Evaluated::new(
      infinity(!y.neg),
      if y.exp == SPECIAL {
        0
      } else {
        DIV_ZERO
      },
    )
  }
  if x.neg && (!plus_one || x.exp >= 0) {
    return Evaluated::new(indefinite(), INVALID)
  }
  if x.exp == SPECIAL {
    return multiply(f, y, x)
  }
  if !plus_one && x.sig == TOP {
    let exponent = if x.exp < 0 { -x.exp } else { x.exp }
    let integral = normalized(x.exp < 0, 63, exponent.to_uint64())
    if x.exp == 0 || y.exp == ZERO || y.exp == SPECIAL {
      return multiply(f, y, integral)
    }
    // FYL2X reports precision even for nonzero integer logarithms.
    // For powers below one the measured magnitude approaches the
    // integer from below. Keep that direction through the product,
    // including ties and a possible carry back into a normal result.
    if x.exp < 0 {
      let p = @bigint.BigInt::from_int(exponent) *
        @bigint.BigInt::from_uint64(y.sig)
      return round_fixed(f, !y.neg, (p << FRACTION) - 1N, exponent=y.exp - 63)
    }
    return inexact_approximation(f, multiply(f, y, integral))
  }
  let sign = if plus_one { x.neg } else { x.exp < 0 }
  let neg = sign != y.neg
  if y.exp == ZERO {
    return Evaluated::new(zero(neg), 0)
  }
  if y.exp == SPECIAL {
    return Evaluated::new(infinity(neg), 0)
  }
  let sig = @bigint.BigInt::from_uint64(x.sig)
  let (mag, exp) = if plus_one && x.exp < -96 {
    ((sig << (2 * FRACTION - 63)) / ln2, x.exp)
  } else {
    let log = if plus_one && x.exp < 96 {
      let term = sig << (FRACTION - 63 + x.exp)
      let unit = 1N << FRACTION
      log_fraction(if x.neg { unit - term } else { unit + term })
    } else {
      log_fraction(sig << (FRACTION - 63)) +
      @bigint.BigInt::from_int(x.exp) * (1N << FRACTION)
    }
    (if log < 0N { 0N - log } else { log }, 0)
  }
  if mag.is_zero() {
    return Evaluated::new(zero(neg), 0)
  }
  let product = mag * @bigint.BigInt::from_uint64(y.sig)
  round_fixed(f, neg, product, exponent=exp + y.exp - 63)
}

///|
/// F2XM1 has a defined finite input interval of [-1,1]. Evaluate
/// expm1(x*ln(2)) directly without subtracting nearly equal numbers.
fn exp2m1(f : Format, x : Value) -> Evaluated {
  if x.exp == ZERO {
    return Evaluated::new(x, 0)
  }
  if x.exp == SPECIAL {
    return Evaluated::new(if x.neg { normalized(true, 63, 1UL) } else { x }, 0)
  }
  if x.exp == 0 && x.sig == TOP {
    // The endpoints are exact in value but still set the x87 PE bit.
    return Evaluated::new({ ..x, exp: if x.neg { -1 } else { 0 }, }, INEXACT)
  }
  if x.exp >= 0 {
    // The result outside [-1, 1] is undefined. Retain the operand
    // and match the same precision indication as the endpoints.
    return Evaluated::new(x, INEXACT)
  }
  let z = (@bigint.BigInt::from_uint64(x.sig) * ln2) >> 63
  if x.exp < -96 {
    return round_fixed(f, x.neg, z, exponent=x.exp)
  }
  let t = z >> -x.exp
  let mut term = t
  let mut sum = term
  for i = 2; !term.is_zero(); i = i + 1 {
    term = ((term * t) >> FRACTION) / @bigint.BigInt::from_int(i)
    sum = if x.neg && (i & 1) == 0 { sum - term } else { sum + term }
  }
  round_fixed(f, x.neg, sum)
}

///|
fn scale(f : Format, x : Value, y : Value) -> Evaluated {
  if y.exp == SPECIAL {
    if (x.exp == ZERO && !y.neg) || (x.exp == SPECIAL && y.neg) {
      return Evaluated::new(indefinite(), INVALID)
    }
    return Evaluated::new(if y.neg { zero(x.neg) } else { infinity(x.neg) }, 0)
  }
  if x.exp == ZERO || x.exp == SPECIAL || y.exp == ZERO {
    return Evaluated::new(x, 0)
  }
  // A nonzero fraction truncates to zero but still performs an
  // arithmetic operation. This matters for unmasked tiny results.
  if y.exp < 0 {
    return convert(f, x)
  }
  // A shift >= 2^16 exceeds the full x87 exponent range in either
  // direction. Let rounded handle overflow, underflow and directed modes.
  let delta = if y.exp >= 16 { 65536 } else { (y.sig >> (63 - y.exp)).to_int() }
  rounded(
    f,
    x.neg,
    if y.neg {
      x.exp - delta
    } else {
      x.exp + delta
    },
    x.sig,
    0UL,
  )
}
