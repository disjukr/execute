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
/// Native binary64 has the right precision for the 53-bit mode. A sticky PE
/// and a later store, compare or move hide all intermediate rounding
/// state. Otherwise require an exact result, also valid at 64 bits.
fn Code::fp_wide_result(
  c : Code,
  i : Int32,
  op : Int32,
  left : Int32,
  right : Int32,
  strict : Int32?,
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
  let fail = if strict is Some(flag) {
    c.get(flag)
    c.raw(b"\x50\x45\x04\x40")
    1
  } else {
    0
  }
  if op is (@fp.MUL | @fp.DIV | @fp.SQRT) {
    // Bound the exact product by the number of significant bits.
    // At most 53 significant bits remain when the two fractions
    // have at least 53 trailing zeros between them. A power of two
    // has no fraction and can only change the exponent.
    let a = if op == @fp.MUL { left } else { i }
    let b = if op == @fp.SQRT { i } else { right }
    c.value(FP_VALUE + a)
    c.op(0x7a)
    c.value(FP_VALUE + b)
    c.raw(b"\x7a\x7c\x42\x35\x54")
    c.with_index(0x0d, fail)
    if op != @fp.MUL {
      // Prove the inverse operation exactly. Even this product
      // might otherwise round *up* to the smallest normal.
      c.fp_magnitude(left, double=true)
      c.lit(0x0010000000000000UL)
      c.op(0x51)
      c.with_index(0x0d, fail)
      c.fp_number64(a)
      c.fp_number64(b)
      c.op(0xa2)
      c.fp_number64(left)
      c.op(0x62)
      c.with_index(0x0d, fail)
    }
  } else {
    // Subtract the larger addend first so the difference is exact.
    c.fp_number64(left)
    c.op(0x99)
    c.fp_number64(right)
    c.raw(b"\x99\x66\x04\x7f")
    c.fp_number64(i)
    c.fp_number64(left)
    c.op(0xa1)
    c.fp_number64(right)
    if op == @fp.SUB {
      c.op(0x9a)
    }
    c.raw(b"\x62\x05")
    c.fp_number64(i)
    c.fp_number64(right)
    c.op(if op == @fp.SUB { 0xa0 } else { 0xa1 })
    c.fp_number64(left)
    c.raw(b"\x62\x0b")
    c.with_index(0x0d, fail)
  }
  if strict is Some(_) {
    c.op(0x0b)
  }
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
