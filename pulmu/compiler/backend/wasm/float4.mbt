// SPDX-License-Identifier: MIT

///|
fn Code::splat32(self : Code, word : UInt64) -> Unit {
  self.lit(word)
  self.raw(b"\xa7\xfd\x11")
}

///|
/// abs(x)-1 < 0x007fffff (unsigned) accepts both signs of zero
/// by wrapping them past the top of the subnormal range.
fn Code::subnormal_lanes(self : Code, lo : Int32, hi : Int32) -> Unit {
  self.vector(lo, hi)
  self.with_index(0xfd, 0xe0) // f32x4.abs
  self.splat32(1UL)
  self.with_index(0xfd, 0xb1) // i32x4.sub
  self.splat32(0x007fffffUL)
  self.raw(b"\xfd\x3a") // i32x4.lt_u
}

///|
fn Code::zero_lanes(self : Code) -> Unit {
  self.splat32(0UL)
  self.raw(b"\xfd\x41") // f32x4.eq
}

///|
fn Code::float_op(c : Code, op : Int32) -> Unit {
  c.with_index(
    0xfd,
    match op {
      @fp.ADD => 0xe4
      @fp.SUB => 0xe5
      @fp.MUL => 0xe6
      @fp.DIV => 0xe7
      _ => 0xe3
    },
  )
}

///|
fn Code::unsafe_lanes(c : Code) -> Unit {
  c.with_index(0xfd, 0xe0)
  c.splat32(0x00800001UL)
  c.with_index(0xfd, 0xb1)
  c.splat32(0x7efffffeUL)
  c.raw(b"\xfd\x3c")
}

///|
/// Compute four lanes without publishing a partial result. Leave the
/// reject bit on the stack for either the JIT or the interpreter adapter.
fn Code::checked_float4(
  self : Code,
  op : Int32,
  left : () -> Unit,
  right : () -> Unit,
  same : Bool,
  dest : Int32,
) -> Unit {
  left()
  if op != @fp.SQRT {
    right()
  }
  self.float_op(op)
  self.tee(dest)
  // Absolute bit patterns are signed nonnegative integers. A single
  // comparison rejects infinities and NaNs in the result. A NaN input
  // also makes the result non-finite.
  self.with_index(0xfd, 0xe0)
  self.splat32(0x7f7fffffUL)
  self.raw(b"\xfd\x3b")
  // Find a small lane in either input or the result. Subtracting one
  // sends zero to UINT_MAX. In a product or quotient a rounded zero
  // needs a separate proof that the input was already zero.
  let rounded_zero = op == @fp.MUL || op == @fp.DIV
  self.get(dest)
  self.with_index(0xfd, 0xe0)
  if rounded_zero {
    left()
    self.zero_lanes()
    self.raw(b"\xfd\x50")
    if op == @fp.MUL {
      right()
      self.zero_lanes()
      self.raw(b"\xfd\x50")
    }
  } else {
    self.splat32(1UL)
    self.with_index(0xfd, 0xb1)
  }
  fn fold_magnitude(emit : () -> Unit) -> Unit {
    emit()
    self.with_index(0xfd, 0xe0)
    self.splat32(1UL)
    self.with_index(0xfd, 0xb1)
    self.with_index(0xfd, 0xb7) // i32x4.min_u
  }
  fold_magnitude(left)
  if op != @fp.SQRT && !same {
    fold_magnitude(right)
  }
  // Conservatively include the lowest normal inputs in the fallback.
  self.splat32(if rounded_zero { 0x00800001UL } else { 0x00800000UL })
  self.raw(b"\xfd\x3a\xfd\x50")
  self.raw(b"\xfd\x53")
}

///|
/// The input and result range checks have already succeeded. Return
/// one i32 if any of the four lanes rounded. Test the inverse of each
/// sum against both inputs so the larger addend is always subtracted
/// from the result. A tiny lost addend survives this test even when
/// recomputing the sum in binary64 would round it away.
fn Code::inexact_float4(
  c : Code,
  op : Int32,
  left : () -> Unit,
  right : () -> Unit,
  dest : Int32,
) -> Unit {
  if op == @fp.ADD || op == @fp.SUB {
    c.get(dest)
    right()
    c.float_op(if op == @fp.ADD { @fp.SUB } else { @fp.ADD })
    left()
    c.raw(b"\xfd\x42") // f32x4.ne
    if op == @fp.ADD {
      c.get(dest)
      left()
    } else {
      left()
      c.get(dest)
    }
    c.float_op(@fp.SUB)
    right()
    c.raw(b"\xfd\x42\xfd\x50\xfd\x53")
    return
  }
  // Two finite binary32 significands have at most 48 product bits.
  // Multiply each pair in binary64, including z*y for division and
  // z*z for square root. A rounded binary32 inverse can hide error.
  for high in [false, true] {
    fn promote(src : () -> Unit) -> Unit {
      src()
      if high {
        c.raw(b"\xfd\x1d\x01\xfd\x12") // high half -> low two lanes
      }
      c.raw(b"\xfd\x5f") // f64x2.promote_low_f32x4
    }
    fn result() -> Unit {
      c.get(dest)
    }
    if op == @fp.MUL {
      promote(left)
    } else {
      promote(result)
    }
    if op == @fp.SQRT {
      promote(result)
    } else {
      promote(right)
    }
    c.with_index(0xfd, 0xf2) // f64x2.mul
    if op == @fp.MUL {
      promote(result)
    } else {
      promote(left)
    }
    c.raw(b"\xfd\x48") // f64x2.ne
    if op == @fp.DIV {
      // A zero dividend can yield exact zero with an infinite divisor.
      // The inverse multiplication would be NaN in that lane.
      promote(left)
      c.raw(b"\x42\x00\xfd\x12\xfd\x47\xfd\x4f") // andnot (x == 0)
    }
    if high {
      c.raw(b"\xfd\x50")
    }
  }
  c.raw(b"\xfd\x53")
}

///|
/// Keep a register recurrence in v128. No result escapes until every
/// input and intermediate lane has passed. A failed guard replays the
/// individual instructions with their exception and rounding semantics.
fn Code::float_chain(
  c : Code,
  parts : Array[@optimize.Fragment],
  first : Int32,
  depth : Int32,
) -> Int32 {
  let part = parts[first]
  guard first + 1 < parts.length() &&
    part.end == part.start + 1 &&
    part.step.binary_float4() is Some((_, dst, _)) else {
    return first
  }
  let ops = []
  for i = first; i < parts.length(); i = i + 1 {
    let p = parts[i]
    guard p.end == p.start + 1 &&
      p.step.binary_float4() is Some((op, a, b)) &&
      a == dst else {
      break
    }
    ops.push((op, b))
  }
  guard ops.length() >= 2 else { return first }
  c.raw(b"\x02\x40\x02\x40")
  c.value(@ir.MXCSR)
  c.lit(0x7020UL)
  c.op(0x83)
  c.lit(0x1020UL)
  c.raw(b"\x52\x0d\x00")
  c.subnormal_lanes(dst, dst + 1)
  let mut seen = 1 << (dst - @ir.XMM)
  for (_, b) in ops {
    let bit = 1 << (b - @ir.XMM)
    if (seen & bit) == 0 {
      c.subnormal_lanes(b, b + 1)
      c.raw(b"\xfd\x50")
      seen = seen | bit
    }
  }
  for i, (op, b) in ops {
    if i == 0 {
      c.vector(dst, dst + 1)
    } else {
      c.get(VECTOR)
    }
    if i != 0 && b == dst {
      c.get(VECTOR)
    } else {
      c.vector(b, b + 1)
    }
    c.float_op(op)
    c.tee(VECTOR)
    c.unsafe_lanes()
    c.raw(b"\xfd\x50")
  }
  c.raw(b"\xfd\x53\x0d\x00")
  for lane in 0..<2 {
    c.get(VECTOR)
    c.raw(b"\xfd\x1d")
    c.op(lane)
    c.set(VALUE + dst + lane)
  }
  let end = first + ops.length()
  c.address(parts[end - 1].step.next)
  c.set(VALUE + @ir.PC)
  c.retire(ops.length())
  c.raw(b"\x0c\x01\x0b")
  for i = first; i < end; i = i + 1 {
    c.step(parts[i].step, depth + 1, 1)
  }
  c.op(0x0b)
  end
}

///|
/// Return the newly set precision bit after a successful range check.
fn Code::precision4(
  self : Code,
  op : Int32,
  a : Int32,
  ah : Int32,
  b : Int32,
  bh : Int32,
  ctrl : Int32,
) -> Unit {
  self.value(ctrl)
  self.raw(b"\x42\x20\x83\x50\x04\x7e")
  self.inexact_float4(
    op,
    () => self.vector(a, ah),
    () => self.vector(b, bh),
    VECTOR,
  )
  self.raw(b"\xad\x42\x05\x86\x05\x42\x00\x0b")
}

///|
/// Compute all lanes with standard SIMD when x86 round-to-nearest-even
/// agrees and precision is masked. Results at or below
/// the smallest normal, infinities and NaNs go through the full evaluator.
/// A zero result can be exact, or an underflow hidden by rounding.
fn Code::float4(
  self : Code,
  op : Int32,
  a : Int32,
  ah : Int32,
  b : Int32,
  bh : Int32,
  ctrl : Int32,
) -> Unit {
  self.raw(b"\x02\x7e") // block (result i64)
  self.value(ctrl)
  self.lit(0x7000UL)
  self.op(0x83)
  self.lit(0x1000UL)
  self.raw(b"\x51\x04\x40")
  self.checked_float4(
    op,
    () => self.vector(a, ah),
    () => self.vector(b, bh),
    a == b && ah == bh,
    VECTOR,
  )
  self.raw(b"\x45\x04\x40")
  self.precision4(op, a, ah, b, bh, ctrl)
  self.raw(b"\x0c\x02\x0b\x0b")
  // Recover all four values and their exception bits with the same
  // scalar helper as ADDSS etc. No XMM half has been committed yet.
  self.fp = true
  let desc = @fp.code(op, @fp.F32, @fp.F32, @fp.F32, sse=true)
  for lane in 0..<4 {
    self.lit(desc.lnot().to_uint64())
    self.op(0xa7)
    for id in (if lane < 2 { [a, b] } else { [ah, bh] }) {
      self.value(id)
      if (lane & 1) != 0 {
        self.lit(32UL)
        self.op(0x88)
      }
      self.lit(0UL)
    }
    self.value(ctrl)
    self.with_index(0x10, if self.paged { 1 } else { 0 })
    self.tee(FP_PACKED)
    self.op(0xa7)
    if lane == 0 {
      self.raw(b"\xfd\x11")
    } else {
      self.raw(b"\xfd\x1c")
      self.op(lane)
    }
    self.get(FP_PACKED)
    self.lit(48UL)
    self.op(0x88)
    if lane != 0 {
      self.get(FP_STATUS)
      self.op(0x84)
    }
    self.set(FP_STATUS)
  }
  self.set(VECTOR)
  self.get(FP_STATUS)
  self.op(0x0b)
}
