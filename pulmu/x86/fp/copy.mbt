// SPDX-License-Identifier: MIT

///|
/// FLD and FILD extend normal numbers and signed zeros exactly, regardless
/// of the precision and rounding controls. FST can take the reverse path
/// only if no low bits or exponent range would be lost. A rejected case
/// still needs the original exception and rounding-direction metadata.
fn x87_copy(
  desc : Int32,
  x : UInt64,
  xh : UInt64,
  control : UInt64,
) -> X87Result {
  let src = (desc >> 5) & 7
  let dst = (desc >> 11) & 7
  if dst == EXT {
    match src {
      F32 | F64 => {
        let (shift, bias, sign_bit) = if src == F32 {
          (40, 127, 16)
        } else {
          (11, 1023, 48)
        }
        let sign = (x >> sign_bit) & 32768UL
        let exp = (x >> (63 - shift)).to_int() & (2 * bias + 1)
        let sig = (x << shift) | TOP
        if exp > 0 && exp <= 2 * bias {
          return X87Result::new(sig, sign | (exp + 16383 - bias).to_uint64(), 1)
        }
        if exp == 0 && sig == TOP {
          return X87Result::new(0UL, sign, 1)
        }
      }
      I16 | I32 | I64 => {
        let offset = 64 - integer_bits(src)
        let bits = x << offset
        if bits == 0UL {
          return X87Result::new(0UL, 0UL, 1)
        }
        let neg = bits >= TOP
        let mag = if neg { 0UL - bits } else { bits }
        let n = mag.clz()
        let sign = if neg { 32768UL } else { 0UL }
        return X87Result::new(
          mag << n,
          sign | (16383 + 63 - offset - n).to_uint64(),
          1,
        )
      }
      _ => ()
    }
  } else if src == EXT && (dst == F32 || dst == F64) {
    let (shift, bias, sign) = if dst == F32 {
      (40, 127, 16)
    } else {
      (11, 1023, 48)
    }
    let s = (xh & 32768UL) << sign
    let exp = xh.to_int() & 32767
    if exp == 0 && x == 0UL {
      return X87Result::new(s, 0UL, 2)
    }
    let out = exp - 16383 + bias
    if out >= 1 && out <= 2 * bias && x >= TOP {
      let bits = s | (out.to_uint64() << (63 - shift)) | ((x ^ TOP) >> shift)
      let tail = x << (64 - shift)
      if tail == 0UL {
        return X87Result::new(bits, 0UL, 2)
      }
      // A carry out of the largest exponent can also signal overflow.
      // Only the ordinary range can round by incrementing the encoding.
      if out < 2 * bias {
        let mode = (control.to_int() >> 10) & 3
        let inc = up(mode, s != 0UL, tail, (bits & 1UL) != 0UL)
        let flags = if inc { INEXACT | INCREMENT } else { INEXACT }
        return X87Result::new(
          bits + inc.to_uint64(),
          flags.to_uint64() << 16,
          12,
        )
      }
    }
  }
  let { lo, hi, } = precise(desc, x, xh, 0UL, 0UL, control)
  X87Result::new(lo, hi, 3)
}

///|
/// Infinities, normal values and signed zeros have an ordered raw
/// encoding. Do not compare pseudo-denormals or NaNs as integers.
fn ordered_extended(sig : UInt64, high : UInt64) -> Bool {
  let e = high & 32767UL
  if e == 0UL {
    sig == 0UL
  } else {
    sig >= TOP && (e != 32767UL || sig == TOP)
  }
}

///|
fn x87_compare(
  desc : Int32,
  a : UInt64,
  ah : UInt64,
  b : UInt64,
  bh : UInt64,
  control : UInt64,
) -> X87Result {
  let right = (desc >> 8) & 7
  if ordered_extended(a, ah) {
    let (y, yh, valid) = if right == EXT {
      (b, bh, ordered_extended(b, bh))
    } else {
      let { lo: sig, hi: high, route, } = x87_copy(
        code(COPY, right, right, EXT),
        b,
        bh,
        control,
      )
      (sig, high, route == 1)
    }
    if valid {
      if (ah == yh && a == y) || (a == 0UL && y == 0UL) {
        return X87Result::new(0UL, 0x40000000UL, 9)
      }
      let negative = ah >= 32768UL
      let below = if negative != (yh >= 32768UL) {
        negative
      } else {
        negative != (ah < yh || (ah == yh && a < y))
      }
      return X87Result::new(0UL, below.to_uint64() << 24, 9)
    }
  }
  let { lo, hi, } = precise(desc, a, ah, b, bh, control)
  X87Result::new(lo, hi, 10)
}

///|
/// FIST and FISTTP share the significand rounding logic with the
/// precise path. Valid integer results never require a host float or
/// a signed conversion, including the negative 64-bit endpoint.
fn x87_integer(
  desc : Int32,
  x : UInt64,
  xh : UInt64,
  control : UInt64,
) -> X87Result {
  let e = (xh & 32767UL).to_int()
  if e == 0 && x == 0UL {
    return X87Result::new(0UL, 0UL, 11)
  }
  if e > 0 && e < 32767 && x >= TOP {
    let mode = if (desc & 31) == TRUNCATE {
      3
    } else {
      (control.to_int() >> 10) & 3
    }
    let dst = (desc >> 11) & 7
    let { word: lo, flags, } = integer_bits_result(
      x,
      e - 16383,
      xh >= 32768UL,
      dst,
      mode,
    )
    return X87Result::new(lo, flags.to_uint64() << 16, 11)
  }
  let { lo, hi, } = precise(desc, x, xh, 0UL, 0UL, control)
  X87Result::new(lo, hi, 3)
}
