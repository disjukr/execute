// SPDX-License-Identifier: MIT

///|
fn Code::fp_number64(c : Code, id : Int32) -> Unit {
  c.value(FP_VALUE + id)
  c.op(0xbf)
}

///|
fn Code::fp_calculate64(
  c : Code,
  i : Int32,
  op : Int32,
  left : Int32,
  right : Int32,
) -> Unit {
  c.fp_number64(left)
  if op == @fp.SQRT {
    c.op(0x9f)
  } else {
    c.fp_number64(right)
    c.op(
      match op {
        @fp.ADD => 0xa0
        @fp.SUB => 0xa1
        @fp.MUL => 0xa2
        _ => 0xa3
      },
    )
  }
  c.op(0xbd)
  c.set(c.slot(FP_VALUE + i))
}

///|
/// Return a signed value which is positive exactly for a magnitude
/// increment and zero for an exact result. For sums this is the raw
/// signed binary64 residual, so either zero has to count as exact.
fn Code::fp_error64(
  c : Code,
  i : Int32,
  op : Int32,
  left : Int32,
  right : Int32,
) -> Unit {
  if op is (@fp.ADD | @fp.SUB) {
    // Subtract the larger addend first. A tiny nonzero term can
    // disappear in a sum even when the larger addend is unchanged.
    c.fp_number64(left)
    c.op(0x99)
    c.fp_number64(right)
    c.raw(b"\x99\x66\x04\x7c")
    c.fp_number64(i)
    c.fp_number64(left)
    c.op(0xa1)
    c.fp_number64(right)
    c.op(if op == @fp.ADD { 0xa1 } else { 0xa0 })
    c.op(0x05)
    c.fp_number64(i)
    c.fp_number64(right)
    c.op(if op == @fp.ADD { 0xa1 } else { 0xa0 })
    c.fp_number64(left)
    c.raw(b"\xa1\x0b\xbd")
    c.value(FP_VALUE + i)
    c.lit(0x8000000000000000UL)
    c.raw(b"\x83\x85")
    return
  }
  // The guard excluded every zero except a genuine zero. Never
  // insert an implicit leading bit for that case.
  c.fp_magnitude(i, double=true)
  c.raw(b"\x50\x04\x7e\x42\x00\x05")
  let a = if op == @fp.MUL { left } else { i }
  let b = if op == @fp.SQRT { i } else { right }
  let z = if op == @fp.MUL { i } else { left }
  // Same bounded integer residual as product_error in x86/fp/double.mbt.
  // The shift is at least 51. Exponent and sign bits of z drop out,
  // and signs shifted into exponents are multiples of 64.
  fn sig(id : Int32) -> Unit {
    c.value(FP_VALUE + id)
    c.lit(0xfffffffffffffUL)
    c.op(0x83)
    c.lit(0x10000000000000UL)
    c.op(0x84)
  }
  fn exp(id : Int32) -> Unit {
    c.value(FP_VALUE + id)
    c.raw(b"\x42\x34\x88")
  }
  fn scaled() -> Unit {
    c.value(FP_VALUE + z)
    c.lit(1075UL)
    exp(z)
    c.op(0x7c)
    exp(a)
    c.op(0x7d)
    exp(b)
    c.raw(b"\x7d\x86")
  }
  if op == @fp.MUL {
    scaled()
  }
  sig(a)
  sig(b)
  c.op(0x7e)
  if op != @fp.MUL {
    scaled()
  }
  c.raw(b"\x7d\x0b")
}

///|
/// Track precision locally until the last guard in this stage.
/// Bit 8 distinguishes PC=64, which still needs exact results.
/// Only the last arithmetic instruction can publish a new C1.
fn Code::fp_round64(
  c : Code,
  i : Int32,
  op : Int32,
  left : Int32,
  right : Int32,
  state : Int32,
  last : Bool,
) -> Unit {
  if !last {
    // Skip an intermediate test in PC=53 once PE is sticky.
    c.get(state)
    c.raw(b"\x42\x20\x52\x04\x40")
  }
  if !last && op == @fp.MUL {
    // The product discards either 52 or 53 fraction bits. Exponent
    // parity distinguishes the two. If a power of two is a factor,
    // its raw bits contribute at least 52 zeros and the shift is
    // always 52. A zero operand contributes at least 63 zeros.
    c.value(FP_VALUE + left)
    c.op(0x7a)
    c.value(FP_VALUE + right)
    c.raw(b"\x7a\x7c")
    c.value(FP_VALUE + left)
    c.value(FP_VALUE + right)
    c.op(0x85)
    c.value(FP_VALUE + i)
    c.raw(b"\x85\x42\x34\x88\x42\x01\x83\x7c\x42\x35\x54")
  } else {
    c.fp_error64(i, op, left, right)
    if last {
      c.tee(c.slot(FP_TEMP))
    }
    // Both signs of zero are exact. No integer residual can
    // equal INT64_MIN, so the same test works for all operations.
    c.raw(b"\x42\x01\x86\x50\x45")
  }
  c.raw(b"\x04\x40")
  c.get(state)
  c.raw(b"\x42\x20\x56")
  c.with_index(0x0d, if last { 1 } else { 2 })
  c.lit(32UL)
  if last {
    c.value(FP_TEMP)
    c.raw(b"\x42\x00\x55\xad\x42\x09\x86\x84")
  }
  c.set(state)
  c.op(0x0b)
  if !last {
    c.op(0x0b)
  }
}

///|
/// Guard the exponent range before using a native result. For MUL
/// and DIV a zero can also come from gradual underflow.
fn Code::fp_wide_result(
  c : Code,
  i : Int32,
  op : Int32,
  left : Int32,
  right : Int32,
  state : Int32,
  final_round~ : Bool,
) -> Unit {
  c.fp_calculate64(i, op, left, right)
  if op is (@fp.MUL | @fp.DIV) {
    // Extended arithmetic has a wider exponent range than binary64.
    // Include rounding to the smallest normal in the slow path.
    c.fp_magnitude(i, double=true)
    c.lit(0x0010000000000001UL)
    c.op(0x7d)
    c.lit(0x7fdfffffffffffffUL)
    c.raw(b"\x5a\x04\x40")
    c.fp_magnitude(i, double=true)
    c.raw(b"\x50\x45\x0d\x01")
    c.fp_magnitude(left, double=true)
    c.raw(b"\x50\x45")
    if op == @fp.MUL {
      c.fp_magnitude(right, double=true)
      c.raw(b"\x50\x45\x71")
    }
    c.raw(b"\x0d\x01\x0b")
  } else {
    c.fp_double_input(i)
  }
  c.fp_round64(i, op, left, right, state, final_round)
}

///|
/// The extended input is an exact binary64. Keep both signs of zero,
/// decline all underflow and overflow cases before publishing the store.
/// FP_TEMP survives translation just as it does for integer conversions.
fn Code::fp_wide_store(c : Code, id : Int32) -> Unit {
  c.fp_magnitude(id, double=true)
  c.tee(c.slot(FP_TEMP))
  c.lit(0x3810000000000000UL)
  c.op(0x7d)
  c.lit(0x47efffffe0000000UL - 0x3810000000000000UL)
  c.op(0x56)
  c.value(FP_TEMP)
  c.raw(b"\x50\x45\x71\x0d\x00")
  c.value(FP_VALUE + id)
  c.raw(b"\xbf\xb6\xbc\xad")
  c.tee(c.slot(FP_BITS))
  c.raw(b"\xa7\xbe\xbb\xbd")
  c.set(c.slot(FP_TEMP))
  c.value(FP_BITS)
}

///|
/// Set C1 from the magnitude change after each successful conversion.
/// PE remains sticky across the other stores in this expression.
fn Code::fp_wide_status(c : Code, id : Int32) -> Unit {
  c.value(@ir.FSW)
  c.lit(0xfdffUL)
  c.op(0x83)
  c.value(FP_TEMP)
  c.value(FP_VALUE + id)
  c.raw(b"\x52\xad\x42\x05\x86\x84")
  c.value(FP_TEMP)
  c.lit(0x7fffffffffffffffUL)
  c.op(0x83)
  c.fp_magnitude(id, double=true)
  c.raw(b"\x56\xad\x42\x09\x86\x84")
  c.set(VALUE + @ir.FSW)
}
