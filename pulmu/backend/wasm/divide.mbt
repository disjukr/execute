// SPDX-License-Identifier: MIT

///|
const REMAINDER = 13

///|
const QUOTIENT = 14

///|
const ITERATIONS = 15

///|
const CARRY_OUT = 16

///|
/// Specialize the common zero-extended dividend to one i64.div_u.
/// Each iteration on the wide path brings down one bit and leaves the
/// next quotient bit at the bottom of the original dividend.
fn Code::quotient(self : Code, hi : Int32, lo : Int32, d : Int32) -> Unit {
  self.value(hi)
  self.raw(b"\x50\x04\x7e")
  self.value(lo)
  self.value(d)
  self.raw(b"\x80\x05")
  self.value(hi)
  self.set(REMAINDER)
  self.value(lo)
  self.set(QUOTIENT)
  self.lit(64UL)
  self.set(ITERATIONS)
  self.raw(b"\x03\x40")
  self.get(REMAINDER)
  self.lit(63UL)
  self.op(0x88)
  self.set(CARRY_OUT)
  self.get(REMAINDER)
  self.lit(1UL)
  self.op(0x86)
  self.get(QUOTIENT)
  self.lit(63UL)
  self.raw(b"\x88\x84")
  self.set(REMAINDER)
  self.get(QUOTIENT)
  self.lit(1UL)
  self.op(0x86)
  self.set(QUOTIENT)
  self.get(CARRY_OUT)
  self.op(0xa7)
  self.get(REMAINDER)
  self.value(d)
  self.raw(b"\x5a\x72\x04\x40")
  self.get(REMAINDER)
  self.value(d)
  self.op(0x7d)
  self.set(REMAINDER)
  self.get(QUOTIENT)
  self.lit(1UL)
  self.op(0x84)
  self.set(QUOTIENT)
  self.op(0x0b)
  self.get(ITERATIONS)
  self.lit(1UL)
  self.op(0x7d)
  self.with_index(0x22, ITERATIONS)
  self.raw(b"\xa7\x0d\x00\x0b")
  self.get(QUOTIENT)
  self.op(0x0b)
}
