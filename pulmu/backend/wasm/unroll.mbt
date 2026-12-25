// SPDX-License-Identifier: MIT

///|
/// A zero input wraps at the guest width. Test (counter - 1) modulo
/// that width so each omitted JNZ is proven taken. Keep one complete
/// iteration of fuel and counter for the scalar exit, including flags.
fn Code::unroll(
  c : Code,
  countdown : @optimize.Countdown,
  plan : @optimize.Unrolled,
) -> Unit {
  let count = plan.count * plan.factor
  c.raw(b"\x02\x40\x03\x40")
  c.get(FUEL)
  c.lit((count + plan.count).to_uint64())
  c.raw(b"\x54\x0d\x01")
  c.value(countdown.counter)
  c.lit(1UL)
  c.op(0x7d)
  if countdown.bits == 32 {
    c.raw(b"\xa7\xad")
  }
  c.lit(plan.factor.to_uint64())
  c.raw(b"\x54\x0d\x01")
  c.step(plan.step, 1, count)
  c.raw(b"\x0c\x00\x0b\x0b")
}
