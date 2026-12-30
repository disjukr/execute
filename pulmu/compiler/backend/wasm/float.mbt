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
/// Require masked, sticky precision for potentially inexact results.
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
  let signed = code == @fp.code(@fp.COPY, @fp.I32, @fp.I32, @fp.F32, sse=true) ||
    code == @fp.code(@fp.COPY, @fp.I64, @fp.I64, @fp.F32, sse=true)
  let narrow = code == @fp.code(@fp.COPY, @fp.F64, @fp.F64, @fp.F32, sse=true)
  guard signed ||
    narrow ||
    (
      (kind == @fp.F32 || kind == @fp.F64) &&
      op >= @fp.ADD &&
      op <= @fp.SQRT &&
      code == @fp.code(op, kind, kind, kind, sse=true)
    ) else {
    return false
  }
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
    self.raw(b"\x54\x0d\x00")
  }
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
  self.raw(b"\x50\x45\x0d\x01")
  // A rounded zero from nonzero inputs can conceal inexact underflow.
  if op == @fp.MUL || op == @fp.DIV {
    magnitude(a)
    self.op(0x50)
    if op == @fp.MUL && b != a {
      magnitude(b)
      self.raw(b"\x50\x72")
    }
    self.raw(b"\x45\x0d\x01")
  }
  self.op(0x0b)
  self.lit(0UL)
  self.set(meta)
  self.raw(b"\x0c\x01\x0b")
  true
}
