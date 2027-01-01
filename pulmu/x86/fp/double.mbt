// SPDX-License-Identifier: MIT

///|
/// Only finite, normal binary64 operands and signed zeros with an
/// exact encoding qualify. Never round a register or take a denormal
/// memory operand without reporting its exception to the caller.
fn double_input(kind : Int32, lo : UInt64, hi : UInt64) -> UInt64 {
  match kind {
    EXT => {
      let e = hi.to_int() & 32767
      let sign = (hi & 0x8000UL) << 48
      if e == 0 && lo == 0UL {
        return sign
      }
      if e < 15361 || e > 17406 || lo < TOP || (lo & 2047UL) != 0UL {
        return 0xffffffffffffffffUL
      }
      sign | ((e - 15360).to_uint64() << 52) | ((lo ^ TOP) >> 11)
    }
    F64 =>
      if normal_or_zero64(lo & 0x7fffffffffffffffUL) {
        lo
      } else {
        0xffffffffffffffffUL
      }
    F32 => {
      let bits = single_input(F32, lo, hi)
      if bits == -1 {
        return 0xffffffffffffffffUL
      }
      @float.Float::reinterpret_from_int(bits)
      .to_double()
      .reinterpret_as_uint64()
    }
    I32 => lo.to_int().to_double().reinterpret_as_uint64()
    I16 => (lo.to_int() << 16 >> 16).to_double().reinterpret_as_uint64()
    _ => 0xffffffffffffffffUL
  }
}

///|
/// Sign of x*y - z for three positive normal binary64 magnitudes,
/// given one correctly rounded product, quotient or square root.
/// Align the 53-bit integer significands without rounding the
/// inverse product. The exponent adjustment is in 51..53. In units
/// of the low product bit, rounding x or y by half an ulp costs at
/// most 2^52, or less than 2^54 for both factors of a square. The
/// full residual therefore fits in signed 64 bits even though the
/// product itself needs 106. The discarded high words cancel.
fn product_error(x : UInt64, y : UInt64, z : UInt64) -> Int64 {
  let shift = 1075 +
    (z >> 52).to_int() -
    (x >> 52).to_int() -
    (y >> 52).to_int()
  let bit = 0x0010000000000000UL
  let a = (x & (bit - 1UL)) | bit
  let b = (y & (bit - 1UL)) | bit
  let c = (z & (bit - 1UL)) | bit
  (a * b - (c << shift)).reinterpret_as_int64()
}

///|
/// PC=53 shares the rounding step with binary64 inside its normal
/// exponent range. Compare to the exact operation for PE and C1.
/// An inverse product rounded a second time can hide either flag.
fn x87_double(op : Int32, a : UInt64, b : UInt64) -> X87Result {
  let x = a.reinterpret_as_double()
  let y = b.reinterpret_as_double()
  let z = binary64_op(op, x, y)
  let word = z.reinterpret_as_uint64()
  let sign = (word >> 48) & 32768UL
  let ax = a & 0x7fffffffffffffffUL
  let ay = b & 0x7fffffffffffffffUL
  let az = word & 0x7fffffffffffffffUL
  if az >= 0x7ff0000000000000UL || az <= 0x0010000000000000UL {
    if az == 0UL &&
      (op == ADD || op == SUB || ax == 0UL || (op == MUL && ay == 0UL)) {
      return X87Result::new(0UL, sign, 15)
    }
    return X87Result::new(0UL, 0UL, 0)
  }
  let flags = if op == ADD || op == SUB {
    // Subtract the larger addend from the rounded sum first.
    let v = if op == ADD { y } else { -y }
    let (res, other) = if ax >= ay { (z - x, v) } else { (z - v, x) }
    if res == other {
      0
    } else if (res > other) != (sign != 0UL) {
      INEXACT | INCREMENT
    } else {
      INEXACT
    }
  } else {
    let delta = match op {
      MUL => -product_error(ax, ay, az)
      DIV => product_error(az, ay, ax)
      _ => product_error(az, az, ax)
    }
    if delta == 0L {
      0
    } else if delta > 0L {
      INEXACT | INCREMENT
    } else {
      INEXACT
    }
  }
  let high = sign | ((az >> 52) + 15360UL) | (flags.to_uint64() << 16)
  X87Result::new(TOP | (word << 11), high, 15)
}
