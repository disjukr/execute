// SPDX-License-Identifier: MIT

///|
pub const EXT = 0

///|
pub const F32 = 1

///|
pub const F64 = 2

///|
pub const I16 = 3

///|
pub const I32 = 4

///|
pub const I64 = 5

///|
pub const U32 = 6

///|
pub const BCD = 7

///|
fn integer_bits(kind : Int32) -> Int32 {
  if kind == I16 {
    16
  } else if kind == I64 {
    64
  } else {
    32
  }
}

///|
fn decode(kind : Int32, lo : UInt64, hi : UInt64, daz : Bool) -> Evaluated {
  match kind {
    EXT => {
      let exp = hi.to_int() & 32767
      let neg = (hi & 32768UL) != 0UL
      if exp == 0 {
        Evaluated::new(
          normalized(neg, -16382, lo),
          if lo != 0UL {
            DENORMAL
          } else {
            0
          },
        )
      } else if lo < TOP {
        Evaluated::new(indefinite(), INVALID)
      } else {
        Evaluated::new(
          {
            neg,
            exp: if exp == 32767 {
              SPECIAL
            } else {
              exp - 16383
            },
            sig: lo,
          },
          0,
        )
      }
    }
    F32 | F64 => unpack(lo, kind == F32, daz)
    _ => {
      let bits = integer_bits(kind)
      let mask = 0xffffffffffffffffUL >> (64 - bits)
      let neg = kind != U32 && ((lo >> (bits - 1)) & 1UL) != 0UL
      let n = (if neg { 0UL - lo } else { lo }) & mask
      Evaluated::new(normalized(neg, 63, n), 0)
    }
  }
}

///|
fn extended(x : Value) -> FPWords {
  let sign = if x.neg { 32768UL } else { 0UL }
  if x.exp == SPECIAL {
    return FPWords::new(x.sig, sign | 32767UL)
  }
  if x.exp == ZERO {
    return FPWords::new(0UL, sign)
  }
  if x.exp < -16382 {
    return FPWords::new(x.sig >> (-16382 - x.exp), sign)
  }
  FPWords::new(x.sig, sign | (x.exp + 16383).to_uint64())
}

///|
#valtype
priv struct IntegerResult {
  word : UInt64
  flags : Int32
}

///|
fn integer(x : Value, kind : Int32, mode : Int32) -> IntegerResult {
  integer_bits_result(x.sig, x.exp, x.neg, kind, mode)
}

///|
fn integer_bits_result(
  sig : UInt64,
  exp : Int32,
  neg : Bool,
  kind : Int32,
  mode : Int32,
) -> IntegerResult {
  let bits = integer_bits(kind)
  let indefinite = 1UL << (bits - 1)
  let mask = 0xffffffffffffffffUL >> (64 - bits)
  if exp >= 64 {
    return { word: indefinite, flags: INVALID, }
  }
  if exp == ZERO {
    return { word: 0UL, flags: 0, }
  }
  let { hi: whole, lo: tail, } = shift(sig, 0UL, 63 - exp)
  let inc = up(mode, neg, tail, (whole & 1UL) != 0UL)
  let n = whole + inc.to_uint64()
  if n > indefinite || (n == indefinite && !neg) {
    return { word: indefinite, flags: INVALID, }
  }
  let flags = if tail == 0UL {
    0
  } else if inc {
    INEXACT | INCREMENT
  } else {
    INEXACT
  }
  { word: (if neg { 0UL - n } else { n }) & mask, flags, }
}

///|
fn format(kind : Int32, ctrl : Int32, sse : Bool) -> Format {
  let mode = if sse { (ctrl >> 13) & 3 } else { (ctrl >> 10) & 3 }
  match kind {
    F32 => { precision: 24, limit: 127, mode, traps: 0, }
    F64 => { precision: 53, limit: 1023, mode, traps: 0, }
    _ => {
      let precision = match (ctrl >> 8) & 3 {
        0 => 24
        2 => 53
        _ => 64
      }
      let traps = if kind == EXT && !sse {
        ctrl.lnot() & (UNDERFLOW | OVERFLOW)
      } else {
        0
      }
      { precision, limit: 16383, mode, traps, }
    }
  }
}
