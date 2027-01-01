// SPDX-License-Identifier: MIT

///|
/// Fixed-point temporaries for transcendental operations. The x87 input
/// and output both have a 64-bit significand and a separate exponent.
const FRACTION = 224

///|
let pi : @bigint.BigInt = 0x3243f6a8885a308d313198a2e03707344a4093822299f31d0082efa98N

///|
/// Some transcendental approximations report precision even when
/// the final multiply or divide is exact. An exact subnormal at that
/// step still counts as an inexact tiny result for the instruction.
fn inexact_approximation(f : Format, r : Evaluated) -> Evaluated {
  let tiny = if r.value.exp < 1 - f.limit { UNDERFLOW } else { 0 }
  Evaluated::new(r.value, r.flags | INEXACT | tiny)
}

///|
fn round_fixed(
  f : Format,
  neg : Bool,
  n : @bigint.BigInt,
  exponent~ : Int32 = 0,
) -> Evaluated {
  let bits = n.bit_length()
  let hi = (n >> (bits - 64)).to_uint64()
  let lo = (n >> (bits - 128)).to_uint64()
  rounded(f, neg, bits - 1 - FRACTION + exponent, hi, lo | 1UL)
}

///|
/// Evaluate atan(z) for 0 <= z <= 1. Apply the angle subtraction
/// identity only once. The series then has |argument| <= 1/2.
fn atan_unit(z : @bigint.BigInt) -> @bigint.BigInt {
  let unit = 1N << FRACTION
  let reduce = z > unit >> 1
  let t = if reduce { ((unit - z) << FRACTION) / (unit + z) } else { z }
  let t2 = (t * t) >> FRACTION
  let mut power = t
  let mut sum = t
  for k = 3; !power.is_zero(); k = k + 2 {
    power = (power * t2) >> FRACTION
    let term = power / @bigint.BigInt::from_int(k)
    sum = if (k & 2) != 0 { sum - term } else { sum + term }
  }
  if reduce {
    (pi >> 2) - sum
  } else {
    sum
  }
}

///|
fn atan2(f : Format, y : Value, x : Value) -> Evaluated {
  if y.exp == ZERO || (x.exp == SPECIAL && y.exp != SPECIAL) {
    return if x.neg {
      round_fixed(f, y.neg, pi)
    } else {
      Evaluated::new(zero(y.neg), 0)
    }
  }
  if x.exp == ZERO || (y.exp == SPECIAL && x.exp != SPECIAL) {
    return round_fixed(f, y.neg, pi >> 1)
  }
  let swap = greater_magnitude(y, x)
  let (a, b) = if swap { (x, y) } else { (y, x) }
  let delta = a.exp - b.exp
  if !swap && !x.neg && (delta < -40 || (delta == -40 && a.sig < b.sig)) {
    // For |y/x| below 2^-40 the observed x87 rounds the quotient
    // directly, even when exact. Subtracting a cubic correction here
    // could spuriously underflow the smallest normal in directed modes.
    return inexact_approximation(f, divide(f, y, x))
  }
  let num = @bigint.BigInt::from_uint64(a.sig) << FRACTION
  let den = @bigint.BigInt::from_uint64(b.sig)
  let ratio = (num / den) >> -delta
  let t = atan_unit(ratio)
  let acute = if swap { (pi >> 1) - t } else { t }
  round_fixed(f, y.neg, if x.neg { pi - acute } else { acute })
}
