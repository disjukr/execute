// SPDX-License-Identifier: MIT

///|
pub(all) struct Reduction {
  op : @x86.Alu
  accumulator : Int32
  counter : Int32
  counter_bits : Int32
}

///|
/// A complete scalar trip reads the next element and reconstructs
/// all arithmetic flags. No input to this trip depends on the flags
/// produced by earlier lanes. In particular ADC and SBB are excluded.
pub fn Countdown::reduction(
  self : Countdown,
  image : @ir.Image,
  plan : Mixed,
) -> Reduction? {
  let steps = self.block.steps
  guard steps.length() == 4 &&
    steps[0].next == steps[1].pc &&
    steps[1].next == steps[2].pc &&
    plan.rights == 1 &&
    plan.stride is (4 | 8) &&
    plan.low == 0UL &&
    plan.extent == plan.stride &&
    plan.alignment == plan.stride &&
    instruction(image, steps[0]) is Some(first) &&
    first.op is Binary(op, Reg(dst), Mem(a)) &&
    op is (Add | Sub | Xor) &&
    first.bits == plan.stride * 8 &&
    a.base == plan.base &&
    a.index < 0 &&
    a.displacement == 0 &&
    a.segment == Flat &&
    a.address_bits == 64 &&
    instruction(image, steps[1])
    is Some({ op: Binary(Add, Reg(base), Imm(n)), bits: 64, .. }) &&
    base == plan.base &&
    n == plan.stride.to_uint64() &&
    dst != base &&
    self.counter != base &&
    self.counter != dst else {
    return None
  }
  Some({ op, accumulator: dst, counter: self.counter, counter_bits: self.bits, })
}
