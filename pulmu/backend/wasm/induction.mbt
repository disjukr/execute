// SPDX-License-Identifier: MIT

///|
/// Reduce a prefix of a counted loop. Always leave a complete final
/// iteration for the normal body, including the carry preserved by DEC.
/// No state changes on a short budget. A zero counter wraps at its width.
fn Code::induction(c : Code, plan : @ir.Induction, count : Int32) -> Unit {
  let start = TARGET
  let trips = FIRST
  let room = REMAINDER
  let sum = SAVED_PTR
  let size = count.to_uint64()
  fn narrow(mask : UInt64) -> Unit {
    if mask != 0xffffffffffffffffUL {
      c.lit(mask)
      c.op(0x83)
    }
  }
  c.raw(b"\x02\x40")
  c.get(FUEL)
  c.lit(size * 2UL)
  c.raw(b"\x54\x0d\x00")
  // min((start - 1) mod 2^width, floor(fuel / size) - 1)
  c.value(plan.counter)
  narrow(plan.mask)
  c.tee(start)
  c.raw(b"\x42\x01\x7d")
  narrow(plan.mask)
  c.tee(trips)
  c.get(FUEL)
  c.lit(size)
  c.raw(b"\x80\x42\x01\x7d")
  c.tee(room)
  c.get(trips)
  c.get(room)
  c.raw(b"\x54\x1b")
  c.tee(trips)
  c.raw(b"\x50\x0d\x00")
  if plan.changes.any(change => change.src == plan.counter) {
    // Sum the counter at the start of each skipped iteration.
    // floor(n/2) * (n-1 + (n&1)) divides before the 64-bit product.
    c.get(start)
    c.get(trips)
    c.op(0x7e)
    c.get(trips)
    c.raw(b"\x42\x01\x88")
    c.get(trips)
    c.raw(b"\x42\x01\x7d")
    c.get(trips)
    c.raw(b"\x42\x01\x83\x7c\x7e\x7d")
    c.set(sum)
  }
  for change in plan.changes {
    c.value(change.dst)
    if change.src == plan.counter {
      c.get(sum)
    } else {
      c.get(trips)
      if change.src >= 0 {
        c.value(change.src)
        c.op(0x7e)
      }
    }
    if change.scale == 0xffffffffffffffffUL {
      c.op(0x7d)
    } else {
      if change.scale != 1UL {
        c.lit(change.scale)
        c.op(0x7e)
      }
      c.op(0x7c)
    }
    narrow(change.mask)
    c.set(VALUE + change.dst)
  }
  c.get(start)
  c.get(trips)
  c.op(0x7d)
  narrow(plan.mask)
  c.set(VALUE + plan.counter)
  c.get(FUEL)
  c.get(trips)
  c.lit(size)
  c.raw(b"\x7e\x7d")
  c.set(FUEL)
  c.op(0x0b)
}
