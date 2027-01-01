// SPDX-License-Identifier: MIT

///|
/// For three nonzero normal magnitudes decide whether the rounded
/// product lost any low bits. Each input has 52 fraction bits and an
/// implicit one. The product has to discard 52 or 53 bits depending on
/// the leading bit, including any carry during rounding.
fn exact_product(x : UInt64, y : UInt64, z : UInt64) -> Bool {
  let zeros = (x | 0x0010000000000000UL).ctz() +
    (y | 0x0010000000000000UL).ctz()
  let shift = 52 +
    1023 +
    (z >> 52).to_int() -
    (x >> 52).to_int() -
    (y >> 52).to_int()
  zeros >= shift
}

///|
fn normal_or_zero64(magnitude : UInt64) -> Bool {
  magnitude == 0UL ||
  (magnitude >= 0x0010000000000000UL && magnitude < 0x7ff0000000000000UL)
}

///|
fn binary64_op(op : Int32, x : Double, y : Double) -> Double {
  match op {
    ADD => x + y
    SUB => x - y
    MUL => x * y
    DIV => x / y
    _ => x.sqrt()
  }
}

///|
/// The all-ones NaN is an unambiguous slow-path marker. For division
/// and square root, test the inverse multiplication for both equality
/// and exactness. A rounded product can equal the input even when the
/// quotient or root was inexact.
fn nearest64(
  op : Int32,
  a : UInt64,
  b : UInt64,
  sticky~ : Bool = false,
) -> FPWords {
  let ax = a & 0x7fffffffffffffffUL
  let ay = b & 0x7fffffffffffffffUL
  if !normal_or_zero64(ax) || !normal_or_zero64(ay) {
    return FPWords::new(0xffffffffffffffffUL, 0UL)
  }
  let x = a.reinterpret_as_double()
  let y = b.reinterpret_as_double()
  let z = binary64_op(op, x, y)
  let word = z.reinterpret_as_uint64()
  let az = word & 0x7fffffffffffffffUL
  if az >= 0x7ff0000000000000UL || az <= 0x0010000000000000UL {
    if az == 0UL &&
      (op == ADD || op == SUB || ax == 0UL || (op == MUL && ay == 0UL)) {
      return FPWords::new(word, 0UL)
    }
    return FPWords::new(0xffffffffffffffffUL, 0UL)
  }
  if sticky {
    return FPWords::new(word, 0UL)
  }
  let exact = match op {
    ADD => if ax >= ay { z - x == y } else { z - y == x }
    SUB => if ax >= ay { x - z == y } else { z + y == x }
    MUL => exact_product(ax, ay, az)
    DIV => z * y == x && exact_product(az, ay, ax)
    _ => z * z == x && exact_product(az, az, ax)
  }
  FPWords::new(word, if exact { 0UL } else { INEXACT.to_uint64() << 16 })
}

///|
/// Common SSE arithmetic with round-to-nearest-even. Pack the low word
/// and the exception metadata into one integer. All ones delegates to
/// the full implementation for NaN selection, unusual exponents, etc.
fn nearest32(
  op : Int32,
  a : Int32,
  b : Int32,
  sticky~ : Bool = false,
) -> UInt64 {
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
  if sticky {
    return word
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

///|
/// Compute an ordinary scalar lane when the caller only needs the
/// result. Precision must already be sticky and masked. All other
/// exceptions, rounding modes and boundary cases use the full evaluator.
pub fn sticky_result(
  desc : Int32,
  a : UInt64,
  b : UInt64,
  control : UInt64,
) -> UInt64 {
  let op = desc & 31
  guard (control & 0x7020UL) == 0x1020UL && op >= ADD && op <= SQRT else {
    return 0xffffffffffffffffUL
  }
  if desc == code(op, F32, F32, F32, sse=true) {
    nearest32(op, a.to_int(), b.to_int(), sticky=true)
  } else if desc == code(op, F64, F64, F64, sse=true) {
    let { lo: n, .. } = nearest64(op, a, b, sticky=true)
    n
  } else {
    0xffffffffffffffffUL
  }
}
