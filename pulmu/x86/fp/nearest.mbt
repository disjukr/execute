// SPDX-License-Identifier: MIT

///|
/// Common SSE arithmetic with round-to-nearest-even. Pack the low word
/// and the exception metadata into one integer. All ones delegates to
/// the full implementation for NaN selection, unusual exponents, etc.
fn nearest32(op : Int32, a : Int32, b : Int32) -> UInt64 {
  let ax = a & 0x7fffffff
  let ay = b & 0x7fffffff
  if ax >= 0x7f800000 ||
    ay >= 0x7f800000 ||
    (ax != 0 && ax < 0x00800000) ||
    (ay != 0 && ay < 0x00800000) {
    return 0xffffffffffffffffUL
  }
  let x = @float.Float::reinterpret_from_int(a)
  let y = @float.Float::reinterpret_from_int(b)
  let z = match op {
    ADD => x + y
    SUB => x - y
    MUL => x * y
    DIV => x / y
    _ => x.sqrt()
  }
  let word = z.reinterpret_as_uint().to_uint64()
  let abs = word & 0x7fffffffUL
  // Include the smallest normal in the slow path. An exact result
  // just below that boundary may have rounded up from a tiny value.
  if abs >= 0x7f800000UL || abs <= 0x00800000UL {
    if abs == 0UL &&
      (op == ADD || op == SUB || ax == 0 || (op == MUL && ay == 0)) {
      return word
    }
    return 0xffffffffffffffffUL
  }
  // Products of two binary32 significands fit exactly in binary64.
  // For sums, subtract the larger input from the rounded result. This
  // also detects an addend too small to affect even a binary64 sum.
  let dx = x.to_double()
  let dy = y.to_double()
  let dz = z.to_double()
  let exact = match op {
    ADD => if ax >= ay { dz - dx == dy } else { dz - dy == dx }
    SUB => if ax >= ay { dx - dz == dy } else { dz + dy == dx }
    MUL => dx * dy == dz
    DIV => dz * dy == dx
    _ => dz * dz == dx
  }
  if exact {
    word
  } else {
    word | (INEXACT.to_uint64() << 48)
  }
}
