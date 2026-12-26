// SPDX-License-Identifier: MIT

///|
/// Execute only complete prefixes. If a boundary could be crossed,
/// fall through without changing the frame, fuel or branch flags.
fn Code::affine(c : Code, plan : @optimize.AffineLoop, depth : Int32) -> Unit {
  let mask = @ir.mask(plan.bits)
  let signed = plan.cc >= 12
  fn trim() -> Unit {
    if plan.bits == 32 {
      c.raw(b"\xa7\xad")
    }
  }
  fn first(op : @optimize.AffineOperand) -> Unit {
    if op.reg < 0 {
      c.lit(op.initial)
    } else {
      c.value(op.reg)
      if op.initial != 0UL {
        c.lit(op.initial)
        c.op(0x7c)
      }
      trim()
    }
    if signed {
      c.lit(1UL << (plan.bits - 1))
      c.op(0x85)
    }
  }
  // Signed comparisons are translated to unsigned biased order. If
  // neither biased operand wraps then the two endpoints suffice.
  fn last(op : @optimize.AffineOperand, tmp : Int32) -> Unit {
    if op.distance != 0UL {
      c.get(tmp)
      c.lit(if op.down { op.distance } else { mask - op.distance })
      c.op(if op.down { 0x54 } else { 0x56 })
      c.raw(b"\x0d\x01")
      c.get(tmp)
      c.lit(op.distance)
      c.op(if op.down { 0x7d } else { 0x7c })
      c.set(tmp)
    }
  }
  fn check_order() -> Unit {
    c.get(FIRST)
    c.get(REMAINDER)
    c.op(
      match plan.cc {
        2 | 12 => 0x5a // exit on >=
        3 | 13 => 0x54 // <
        6 | 14 => 0x56 // >
        _ => 0x58 // <=
      },
    )
    c.raw(b"\x0d\x01")
  }
  let count = plan.count * plan.factor
  c.raw(b"\x02\x40\x03\x40")
  c.get(FUEL)
  c.lit((count + plan.count).to_uint64())
  c.raw(b"\x54\x0d\x01")
  for check in plan.checks {
    c.value(check.reg)
    if check.minimum != 0UL {
      c.lit(check.minimum)
      c.op(0x7d)
    }
    c.lit(0xffffffffUL - check.span)
    c.raw(b"\x56\x0d\x01")
  }
  first(plan.left)
  if plan.cc == 5 {
    first(plan.right)
    c.op(0x7d)
    trim()
    // A descending prefix must finish above zero. An ascending one
    // must begin above zero and remain within the comparison width.
    if plan.left.down {
      c.lit(plan.left.distance)
      c.raw(b"\x58\x0d\x01")
    } else {
      c.lit(1UL)
      c.op(0x7d)
      c.lit(mask - plan.left.distance - 1UL)
      c.raw(b"\x56\x0d\x01")
    }
  } else {
    c.set(FIRST)
    first(plan.right)
    c.set(REMAINDER)
    check_order()
    last(plan.left, FIRST)
    last(plan.right, REMAINDER)
    check_order()
  }
  // An inaccessible header operand stops at the original loop PC.
  c.step(plan.step, depth + 2, count)
  c.raw(b"\x0c\x00\x0b\x0b")
}
