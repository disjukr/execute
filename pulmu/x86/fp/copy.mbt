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
) -> (UInt64, UInt64, Int32) {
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
          return (sig, sign | (exp + 16383 - bias).to_uint64(), 1)
        }
        if exp == 0 && sig == TOP {
          return (0UL, sign, 1)
        }
      }
      I16 | I32 | I64 => {
        let offset = 64 - integer_bits(src)
        let bits = x << offset
        if bits == 0UL {
          return (0UL, 0UL, 1)
        }
        let neg = bits >= TOP
        let mag = if neg { 0UL - bits } else { bits }
        let n = mag.clz()
        let sign = if neg { 32768UL } else { 0UL }
        return (mag << n, sign | (16383 + 63 - offset - n).to_uint64(), 1)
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
      return (s, 0UL, 2)
    }
    let out = exp - 16383 + bias
    if out >= 1 &&
      out <= 2 * bias &&
      x >= TOP &&
      (x & ((1UL << shift) - 1UL)) == 0UL {
      return (
        s | (out.to_uint64() << (63 - shift)) | ((x ^ TOP) >> shift),
        0UL,
        2,
      )
    }
  }
  let (lo, hi) = precise(desc, x, xh, 0UL, 0UL, control)
  (lo, hi, 3)
}
