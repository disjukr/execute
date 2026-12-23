// SPDX-License-Identifier: MIT

///|
/// Carry out of ADD and ADC. The executable expression never overflows,
/// even when adding a carry to the maximum unsigned operand.
pub fn carry(
  a : UInt64,
  b : UInt64,
  mask : UInt64,
  cin : Bool,
) -> Bool where {
  proof_require: within(a, mask) && within(b, mask),
  proof_ensure: r => r == (a + b + (if cin { 1UL } else { 0UL }) > mask),
} {
  let room = mask - b
  a > room || (cin && a == room)
}

///|
/// Borrow out of SUB, CMP and SBB.
pub fn borrow(
  a : UInt64,
  b : UInt64,
  cin : Bool,
) -> Bool where {
  proof_require: a >= 0UL && b >= 0UL,
  proof_ensure: r => r == (a < b + (if cin { 1UL } else { 0UL })),
} {
  a < b || (cin && a == b)
}
