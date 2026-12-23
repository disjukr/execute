// SPDX-License-Identifier: MIT

///|
/// The comparison has completed both scalar reads, in guest order. Reuse
/// those translated physical addresses. A fault in the second read has
/// already exited with the first instruction's MOVZX committed. The first
/// address occupies the divide scratch local between these two steps.
fn Code::compare_tail(c : Code, plan : @optimize.CompareLoop) -> Unit {
  let right = c.slot(plan.right)
  c.value(@ir.ZF)
  c.op(0xa7)
  c.value(plan.limit)
  c.value(plan.index)
  c.op(0x7d)
  c.lit(16UL)
  c.raw(b"\x5a\x71")
  c.get(BUDGET)
  c.get(RETIRED)
  c.op(0x7d)
  c.lit((15 * plan.count).to_uint64())
  c.raw(b"\x5a\x71")
  for address in [REMAINDER, right] {
    c.get(address)
    c.lit(4095UL)
    c.op(0x83)
    c.lit(4080UL)
    c.raw(b"\x58\x71")
  }
  c.raw(b"\x04\x40")
  if c.shared {
    c.acquire_pair(REMAINDER, right)
  }
  c.get(REMAINDER)
  c.raw(b"\xfd\x00\x00\x00")
  c.get(right)
  c.raw(b"\xfd\x00\x00\x00")
  // xor, any_true, eqz. Both streams must agree in every lane.
  c.raw(b"\xfd\x51\xfd\x53\x45\x04\x40")
  c.get(REMAINDER)
  c.mem(0x31, 0, 15)
  c.set(VALUE + plan.temp)
  c.value(plan.index)
  c.lit(15UL)
  c.op(0x7c)
  c.set(VALUE + plan.index)
  // All CMP flags for equal bytes are identical. PC now names the
  // very same fallthrough position after the sixteenth comparison.
  c.retire(plan.count * 15)
  c.op(0x0b)
  if c.shared {
    c.release()
  }
  c.op(0x0b)
}
