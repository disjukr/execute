// SPDX-License-Identifier: MIT

///|
/// Integer representation with a normalized explicit integer bit. Keep
/// exponent range independent from the format selected for rounding.
#valtype
priv struct Value {
  neg : Bool
  exp : Int32
  sig : UInt64
}

///|
const TOP : UInt64 = 0x8000000000000000UL

///|
const SPECIAL = 32768

///|
const ZERO = -32768

///|
const INVALID = 1

///|
const DENORMAL = 2

///|
const DIV_ZERO = 4

///|
const OVERFLOW = 8

///|
const UNDERFLOW = 16

///|
const INEXACT = 32

///|
const INCREMENT = 512

///|
#valtype
priv struct Format {
  precision : Int32
  limit : Int32
  mode : Int32
  traps : Int32
}

///|
fn zero(neg : Bool) -> Value {
  { neg, exp: ZERO, sig: 0UL, }
}

///|
fn infinity(neg : Bool) -> Value {
  { neg, exp: SPECIAL, sig: TOP, }
}

///|
fn indefinite() -> Value {
  { neg: true, exp: SPECIAL, sig: 0xc000000000000000UL, }
}

///|
fn Value::nan(self : Value) -> Bool {
  self.exp == SPECIAL && self.sig != TOP
}

///|
fn Value::signaling(self : Value) -> Bool {
  self.nan() && (self.sig & (TOP >> 1)) == 0UL
}

///|
fn Value::quiet(self : Value) -> Value {
  { ..self, sig: self.sig | (TOP >> 1), }
}

///|
fn normalized(neg : Bool, exp : Int32, sig : UInt64) -> Value {
  if sig == 0UL {
    return zero(neg)
  }
  let k = sig.clz()
  { neg, exp: exp - k, sig: sig << k, }
}

///|
/// Preserve the value and its exception flags as one unboxed result
/// between decoding, arithmetic and rounding.
#valtype
priv struct Evaluated {
  value : Value
  flags : Int32
}

///|
fn Evaluated::new(value : Value, flags : Int32) -> Evaluated {
  { value, flags, }
}

///|
fn unpack(n : UInt64, single : Bool, daz : Bool) -> Evaluated {
  let (m, bias, sign) = if single { (23, 127, 31) } else { (52, 1023, 63) }
  let neg = ((n >> sign) & 1UL) != 0UL
  let exp = (n >> m).to_int() & (bias * 2 + 1)
  let sig = (n << (63 - m)) & (TOP - 1UL)
  if exp == 0 {
    if sig == 0UL || daz {
      return Evaluated::new(zero(neg), 0)
    }
    Evaluated::new(normalized(neg, 1 - bias, sig), DENORMAL)
  } else if exp == bias * 2 + 1 {
    Evaluated::new({ neg, exp: SPECIAL, sig: sig | TOP, }, 0)
  } else {
    Evaluated::new({ neg, exp: exp - bias, sig: sig | TOP, }, 0)
  }
}

///|
/// The input has already been rounded to the destination format.
fn pack(x : Value, single : Bool) -> UInt64 {
  let (m, bias, sign) = if single { (23, 127, 31) } else { (52, 1023, 63) }
  let s = if x.neg { 1UL << sign } else { 0UL }
  if x.exp == ZERO {
    return s
  }
  if x.exp <= -bias {
    return s | (x.sig >> (1 - bias - x.exp) >> (63 - m))
  }
  let exp = if x.exp == SPECIAL { 2 * bias + 1 } else { x.exp + bias }
  s | (exp.to_uint64() << m) | ((x.sig & (TOP - 1UL)) >> (63 - m))
}
