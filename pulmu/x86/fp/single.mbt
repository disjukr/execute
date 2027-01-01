// SPDX-License-Identifier: MIT

///|
/// Return the exact, normal binary32 operand (or signed zero). -1 is
/// a NaN pattern, never an accepted input. Checking the low bits avoids
/// rounding an extended register or an integer before the operation.
fn single_input(kind : Int32, lo : UInt64, hi : UInt64) -> Int32 {
  match kind {
    EXT => {
      let e = hi.to_int() & 32767
      let sign = (hi.to_int() << 16) & 0x80000000
      if e == 0 && lo == 0UL {
        return sign
      }
      if e < 16257 || e > 16510 || lo < TOP || (lo & 0xffffffffffUL) != 0UL {
        return -1
      }
      sign | ((e - 16256) << 23) | ((lo >> 40).to_int() & 0x7fffff)
    }
    F32 => {
      let magnitude = lo.to_int() & 0x7fffffff
      if magnitude == 0 || (magnitude >= 0x00800000 && magnitude < 0x7f800000) {
        lo.to_int()
      } else {
        -1
      }
    }
    I16 | I32 => {
      let n = if kind == I16 { lo.to_int() << 16 >> 16 } else { lo.to_int() }
      if n < -16777216 || n > 16777216 {
        return -1
      }
      @float.Float::from_int(n).reinterpret_as_uint().reinterpret_as_int()
    }
    F64 => {
      let sign = (lo >> 32).to_int() & 0x80000000
      let e = (lo >> 52).to_int() & 2047
      if lo << 1 == 0UL {
        return sign
      }
      if e < 897 || e > 1150 || (lo & 0x1fffffffUL) != 0UL {
        return -1
      }
      sign | ((e - 896) << 23) | ((lo >> 29).to_int() & 0x7fffff)
    }
    _ => -1
  }
}

///|
/// Work in single precision only when both inputs are exactly
/// representable. x87 keeps the wider exponent range, so a zero from
/// underflow, a subnormal or an overflow must use the extended path.
/// The result carries PE and C1 above the low word, or an all-ones
/// sentinel if there is no usable result.
fn x87_single(op : Int32, a : Int32, b : Int32) -> UInt64 {
  let x = @float.Float::reinterpret_from_int(a)
  let y = @float.Float::reinterpret_from_int(b)
  let z = match op {
    ADD => x + y
    SUB => x - y
    MUL => x * y
    DIV => x / y
    _ => x.sqrt()
  }
  let raw = z.reinterpret_as_uint().to_uint64()
  let mag = raw & 0x7fffffffUL
  let ax = a & 0x7fffffff
  let ay = b & 0x7fffffff
  if mag == 0UL && (op == ADD || op == SUB || ax == 0 || (op == MUL && ay == 0)) {
    return raw
  }
  if mag <= 0x00800000UL || mag >= 0x7f800000UL {
    return 0xffffffffffffffffUL
  }
  // Each product has at most 48 significant bits. For addition and
  // subtraction, subtract the larger input before comparing with the
  // smaller one. A very small addend can even disappear in a double
  // sum; comparing with that sum would lose PE and C1.
  let dx = x.to_double()
  let dy = y.to_double()
  let dz = z.to_double()
  let (lhs, rhs) = match op {
    ADD => if ax >= ay { (dz - dx, dy) } else { (dz - dy, dx) }
    SUB => if ax >= ay { (dz - dx, -dy) } else { (dz + dy, dx) }
    MUL => (dz, dx * dy)
    DIV => (dz * dy, dx)
    _ => (dz * dz, dx)
  }
  if lhs == rhs {
    return raw
  }
  // DIV compares the product to the original dividend. All other
  // comparisons use the sign of the result. C1 is an increment in
  // magnitude, including for a negative result.
  let negative = if op == DIV { a < 0 } else { raw >= 0x80000000UL }
  let raised = if (lhs > rhs) != negative {
    INEXACT | INCREMENT
  } else {
    INEXACT
  }
  raw | (raised.to_uint64() << 32)
}

///|
/// PC=24 with an operand wider than binary32. Every representable
/// answer *and* every midpoint in this range has at least 28 trailing
/// zero bits in binary64. A nearest result strictly between them
/// cannot cross either boundary. It is necessarily inexact, and its
/// position relative to the binary32 answer gives the direction.
fn x87_mixed(op : Int32, a : UInt64, b : UInt64) -> UInt64 {
  let d = binary64_op(op, a.reinterpret_as_double(), b.reinterpret_as_double())
  if (d.reinterpret_as_uint64() & 0xfffffffUL) == 0UL {
    return 0xffffffffffffffffUL
  }
  let z = @float.Float::from_double(d)
  let bits = z.reinterpret_as_uint().to_uint64()
  let mag = bits & 0x7fffffffUL
  if mag <= 0x00800000UL || mag >= 0x7f800000UL {
    return 0xffffffffffffffffUL
  }
  let flags = if z.to_double().abs() > d.abs() {
    INEXACT | INCREMENT
  } else {
    INEXACT
  }
  bits | (flags.to_uint64() << 32)
}

///|
/// Adjust a nearest PC=24 result for the rounding control in FCW.
/// The low word holds a finite binary32, the high word only the
/// new PE and C1. A caller must exclude inexact results at or below
/// the smallest normal. All ones requests the precise handler.
///
/// PC=24 still uses the extended exponent range. When PE is set,
/// C1 tells which endpoint nearest selected. Move one binary32 step
/// only when the requested direction needs the other endpoint.
/// Retry cancellation under RC=down to get the exact zero sign.
pub fn single_directed(packed : UInt64, op : Int32, control : UInt64) -> UInt64 {
  let mode = (control >> 10).to_int() & 3
  if mode == 0 || packed == 0xffffffffffffffffUL {
    return packed
  }
  if packed >> 32 == 0UL {
    if mode == 1 && (op == ADD || op == SUB) && (packed & 0x7fffffffUL) == 0UL {
      return 0xffffffffffffffffUL
    }
    return packed
  }
  let up = if (packed & 0x80000000UL) != 0UL { mode == 1 } else { mode == 2 }
  let increment = INCREMENT.to_uint64() << 32
  if up == ((packed & increment) != 0UL) {
    return packed
  }
  if up {
    if (packed & 0x7fffffffUL) == 0x7f7fffffUL {
      return 0xffffffffffffffffUL
    }
    return (packed + 1UL) | increment
  }
  // Both fast paths exclude the smallest normal and subnormals.
  (packed - 1UL) ^ increment
}

///|
fn single_result(packed : UInt64, route : Int32) -> X87Result {
  let exp = (packed >> 23) & 255UL
  let high = ((packed >> 16) & 0x8000UL) | (packed >> 32 << 16)
  if exp == 0UL {
    return X87Result::new(0UL, high, route)
  }
  return X87Result::new(TOP | (packed << 40), high | (exp + 16256UL), route)
}

///|
fn x87_binary(
  desc : Int32,
  x : UInt64,
  xh : UInt64,
  y : UInt64,
  yh : UInt64,
  control : UInt64,
) -> X87Result {
  let op = desc & 31
  let mut route = 5
  if (control & 0x33fUL) == 0x3fUL && ((desc >> 11) & 7) == EXT {
    let a = single_input((desc >> 5) & 7, x, xh)
    let b = if op == SQRT { a } else { single_input((desc >> 8) & 7, y, yh) }
    if a != -1 && b != -1 {
      let packed = single_directed(x87_single(op, a, b), op, control)
      if packed != 0xffffffffffffffffUL {
        return single_result(packed, 6)
      }
      route = 8
    } else {
      route = 7
    }
  }
  // Reject full extended registers before unpacking either input.
  // The second operand of SQRT is unused.
  let pc53 = (control & 0xf3fUL) == 0x23fUL
  if (route == 7 || pc53) &&
    ((desc >> 11) & 7) == EXT &&
    (desc != op || ((x | (if op == SQRT { x } else { y })) & 2047UL) == 0UL) {
    let a = double_input((desc >> 5) & 7, x, xh)
    let b = if op == SQRT { a } else { double_input((desc >> 8) & 7, y, yh) }
    if a != 0xffffffffffffffffUL && b != 0xffffffffffffffffUL {
      if pc53 {
        let fast = x87_double(op, a, b)
        // Trace 15 has exact binary64 inputs and a PC53 result.
        if fast.route == 15 {
          return fast
        }
      } else {
        let packed = single_directed(x87_mixed(op, a, b), op, control)
        // Trace 14 distinguishes mixed inputs from pure PC24 (trace 6).
        if packed != 0xffffffffffffffffUL {
          return single_result(packed, 14)
        }
      }
    }
  }
  // Two normal ST registers have no source exceptions or NaNs.
  // Use the full exponent range and the usual rounding path without
  // decoding a general memory format or converting the destination.
  if desc == op && x >= TOP && y >= TOP {
    let e = xh.to_int() & 32767
    let f = yh.to_int() & 32767
    if e > 0 && e < 32767 && f > 0 && f < 32767 {
      let a : Value = { neg: (xh & 32768UL) != 0UL, exp: e - 16383, sig: x, }
      let b : Value = { neg: (yh & 32768UL) != 0UL, exp: f - 16383, sig: y, }
      let { value, flags, } = basic_arithmetic(
        op,
        format(EXT, control.to_int(), false),
        a,
        b,
      )
      let { lo, hi, } = extended(value)
      return X87Result::new(lo, hi | (flags.to_uint64() << 16), route)
    }
  }
  let { lo, hi, } = precise(desc, x, xh, y, yh, control)
  { lo, hi, route, }
}
