// SPDX-License-Identifier: MIT

///|
/// FXTRACT returns a normalized significand above the signed exponent.
/// Both results are exact and independent of the precision control.
fn extract_part(op : Int32, lo : UInt64, hi : UInt64) -> X87Result {
  let { value: x, flags, } = decode(EXT, lo, hi, false)
  let exponent = op == EXPONENT
  let (part, status) = if x.nan() {
    (x.quiet(), flags | x.signaling().to_int())
  } else if x.exp == ZERO {
    (if exponent { infinity(true) } else { x }, DIV_ZERO)
  } else if x.exp == SPECIAL {
    (if exponent { infinity(false) } else { x }, 0)
  } else if exponent {
    let mag = if x.exp < 0 { -x.exp } else { x.exp }
    (normalized(x.exp < 0, 63, mag.to_uint64()), flags)
  } else {
    ({ ..x, exp: 0, }, flags)
  }
  let { lo: sig, hi: high, } = extended(part)
  X87Result::new(sig, high | (status.to_uint64() << 16), 4)
}

///|
/// Packed decimal has 18 digits (least significant first) and a
/// separate sign bit. In particular, a zero magnitude can be negative.
fn unpack_decimal(lo : UInt64, hi : UInt64) -> X87Result {
  let mut n = ((hi >> 4) & 15UL) * 10UL + (hi & 15UL)
  for i in 0..<16 {
    n = n * 10UL + ((lo >> (60 - i * 4)) & 15UL)
  }
  let { lo: sig, hi: high, } = extended(
    normalized((hi & 0x8000UL) != 0UL, 63, n),
  )
  X87Result::new(sig, high, 4)
}

///|
fn pack_decimal(lo : UInt64, hi : UInt64, control : UInt64) -> X87Result {
  let { value: x, .. } = decode(EXT, lo, hi, false)
  let { word, flags, } = integer(x, I64, (control.to_int() >> 10) & 3)
  let mut n = if x.neg { 0UL - word } else { word }
  // Check the rounded magnitude. Overflow replaces PE/C1 with IE.
  if (flags & INVALID) != 0 || n >= 1000000000000000000UL {
    return X87Result::new(0xc000000000000000UL, 0x1ffffUL, 4)
  }
  let mut digits = 0UL
  for i in 0..<16 {
    digits = digits | ((n % 10UL) << (4 * i))
    n = n / 10UL
  }
  let high = (hi & 0x8000UL) | ((n / 10UL) << 4) | (n % 10UL)
  X87Result::new(digits, high | (flags.to_uint64() << 16), 4)
}
