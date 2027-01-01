// SPDX-License-Identifier: MIT

///|
fn Code::as_float(self : Code, w : Int32, a : Int32) -> Unit {
  if self.typed is Some(_) && self.read_real(w, a) {
    return
  }
  self.value(a)
  if w == 32 {
    self.raw(b"\xa7\xbe")
  } else {
    self.op(0xbf)
  }
}

///|
fn Code::float_bits(self : Code, w : Int32) -> Unit {
  if w == 32 {
    self.raw(b"\xbc\xad")
  } else {
    self.op(0xbd)
  }
}

///|
fn Code::float_binary(
  self : Code,
  op : @x86.FloatOp,
  w : Int32,
  a : Int32,
  b : Int32,
) -> Unit {
  self.float_result(op, w, a, b)
  if !(op is Predicate(_)) {
    self.float_bits(w)
  }
}

///|
fn Code::float_result(
  self : Code,
  op : @x86.FloatOp,
  w : Int32,
  a : Int32,
  b : Int32,
) -> Unit {
  if op != FSqrt {
    self.as_float(w, a)
  }
  self.as_float(w, b)
  let delta = if w == 32 { 0 } else { 14 }
  match op {
    Predicate(p) => {
      self.op((if w == 32 { 0x5b } else { 0x61 }) + p * 2)
      self.op(0xad)
      return
    }
    FAdd => self.op(0x92 + delta)
    FSub => self.op(0x93 + delta)
    FMul => self.op(0x94 + delta)
    FDiv => self.op(0x95 + delta)
    FSqrt => self.op(0x91 + delta)
    _ => abort("unlowered float operation")
  }
}

///|
/// Check local exits at the given depth. A scalar fallback evaluates
/// the current instruction. A private walk retries the current trip
/// before publishing any writes to the frame or guest memory.
fn Code::checked_arithmetic(
  self : Code,
  op : Int32,
  kind : Int32,
  a : Int32,
  b : Int32,
  dest : Int32,
  fail : Int32,
) -> Unit {
  let (width, mask, normal, infinity) = if kind == @fp.F32 {
    (32, 0x7fffffffUL, 0x00800000UL, 0x7f800000UL)
  } else {
    (64, 0x7fffffffffffffffUL, 0x0010000000000000UL, 0x7ff0000000000000UL)
  }
  fn magnitude(id : Int32) -> Unit {
    self.value(id)
    self.lit(mask)
    self.op(0x83)
  }
  fn reject_subnormal(id : Int32) -> Unit {
    magnitude(id)
    self.lit(1UL)
    self.op(0x7d)
    self.lit(normal - 1UL)
    self.op(0x54)
    self.with_index(0x0d, fail)
  }
  reject_subnormal(a)
  if b != a {
    reject_subnormal(b)
  }
  let action : @x86.FloatOp = match op {
    @fp.ADD => FAdd
    @fp.SUB => FSub
    @fp.MUL => FMul
    @fp.DIV => FDiv
    _ => FSqrt
  }
  self.float_binary(action, width, a, if op == @fp.SQRT { a } else { b })
  self.tee(dest)
  self.lit(mask)
  self.op(0x83)
  self.tee(FP_PACKED)
  // Rounding to the smallest normal can still signal underflow.
  self.lit(normal + 1UL)
  self.op(0x7d)
  self.lit(infinity - normal - 1UL)
  self.raw(b"\x5a\x04\x40")
  self.get(FP_PACKED)
  self.raw(b"\x50\x45")
  self.with_index(0x0d, fail + 1)
  // A rounded zero from nonzero inputs can conceal inexact underflow.
  if op == @fp.MUL || op == @fp.DIV {
    magnitude(a)
    self.op(0x50)
    if op == @fp.MUL && b != a {
      magnitude(b)
      self.raw(b"\x50\x72")
    }
    self.op(0x45)
    self.with_index(0x0d, fail + 1)
  }
  self.op(0x0b)
}

///|
/// The positive binary64 midpoint 2^31 - 0.5 rounds out of range.
/// The adjacent binary32 value below 2^31 is already integral.
/// Keep both signed zeros. Leave subnormals (including DAZ), the
/// negative endpoint, NaNs and infinities to the full evaluator.
fn Code::guard_integer(
  self : Code,
  a : Int32,
  single : Bool,
  fail : Int32,
) -> Unit {
  let (mask, normal, bound) = if single {
    (0x7fffffffUL, 0x00800000UL, 0x4f000000UL)
  } else {
    (0x7fffffffffffffffUL, 0x0010000000000000UL, 0x41dfffffffe00000UL)
  }
  self.value(a)
  self.lit(mask)
  self.op(0x83)
  self.tee(FP_PACKED)
  self.lit(normal)
  self.op(0x7d)
  self.lit(bound - normal)
  self.op(0x5a)
  self.get(FP_PACKED)
  self.raw(b"\x50\x45\x71")
  self.with_index(0x0d, fail)
}

///|
/// The caller has proved the range before this trapping conversion
/// and has checked nearest mode unless truncation is explicit.
fn Code::integer_lane(self : Code, code : Int32, a : Int32) -> Unit {
  let single = ((code >> 5) & 7) == @fp.F32
  self.as_float(if single { 32 } else { 64 }, a)
  if (code & 31) == @fp.COPY {
    self.op(if single { 0x90 } else { 0x9e })
  }
  self.op(if single { 0xa8 } else { 0xaa })
  self.op(0xad)
}

///|
/// Potentially inexact floating results need masked, sticky PE.
/// The result is speculative until all normal-range checks have passed.
/// A rejected lane falls through to the complete SSE evaluator.
fn Code::nearest_sse(
  self : Code,
  code : Int32,
  a : Int32,
  b : Int32,
  ctrl : Int32,
  dest : Int32,
  meta : Int32,
) -> Bool {
  let op = code & 31
  let kind = (code >> 11) & 7
  if kind == @fp.I32 {
    let single = ((code >> 5) & 7) == @fp.F32
    self.raw(b"\x02\x40\x02\x40")
    if op == @fp.COPY {
      self.value(ctrl)
      self.lit(0x6000UL)
      self.raw(b"\x83\x50\x45\x0d\x00")
    }
    self.guard_integer(a, single, 0)
    // Converting the signed integer back is exact. Fractional
    // inputs are small enough, larger inputs were already integral.
    // Comparing with the source leaves both zeros exact. Return PE
    // in the ordinary metadata so unmasked exceptions still trap.
    self.as_float(if single { 32 } else { 64 }, a)
    self.integer_lane(code, a)
    self.tee(dest)
    if single {
      self.raw(b"\xa7\xb2\x5c")
    } else {
      self.raw(b"\xa7\xb7\x62")
    }
    self.raw(b"\xad\x42\x15\x86")
    self.set(meta)
    self.raw(b"\x0c\x01\x0b")
    return true
  }
  let signed = code == @fp.code(@fp.COPY, @fp.I32, @fp.I32, @fp.F32, sse=true) ||
    code == @fp.code(@fp.COPY, @fp.I64, @fp.I64, @fp.F32, sse=true)
  let narrow = code == @fp.code(@fp.COPY, @fp.F64, @fp.F64, @fp.F32, sse=true)
  guard signed || narrow || @ir.sse_arithmetic(code) else { return false }
  self.raw(b"\x02\x40\x02\x40")
  self.value(ctrl)
  self.lit(0x7020UL)
  self.op(0x83)
  self.lit(0x1020UL)
  self.op(0x52)
  if narrow {
    // In the inclusive normal binary32 interval, losing any of the
    // bottom 29 fraction bits is the only possible exception. Exact
    // conversions (including signed zero) work under every MXCSR.
    self.value(a)
    self.lit(0x1fffffffUL)
    self.raw(b"\x83\x50\x45\x71")
  }
  self.raw(b"\x0d\x00")
  if signed || narrow {
    if narrow {
      // Test the source, not the rounded result. A value below the
      // minimum normal can round up to it and still raise underflow.
      let smallest = 0x3810000000000000UL
      let largest = 0x47efffffe0000000UL
      self.value(a)
      self.lit(0x7fffffffffffffffUL)
      self.op(0x83)
      self.tee(FP_PACKED)
      self.lit(smallest)
      self.op(0x7d)
      self.lit(largest - smallest)
      self.op(0x56)
      self.get(FP_PACKED)
      self.raw(b"\x50\x45\x71\x0d\x00")
    }
    // Convert once from the original format, also at i64 midpoints.
    self.value(a)
    if narrow {
      self.raw(b"\xbf\xb6")
    } else if ((code >> 5) & 7) == @fp.I32 {
      self.raw(b"\xa7\xb2")
    } else {
      self.op(0xb4)
    }
    self.float_bits(32)
    self.set(dest)
    self.lit(0UL)
    self.set(meta)
    self.raw(b"\x0c\x01\x0b")
    return true
  }
  self.checked_arithmetic(op, kind, a, b, dest, 0)
  self.lit(0UL)
  self.set(meta)
  self.raw(b"\x0c\x01\x0b")
  true
}
