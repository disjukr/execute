// SPDX-License-Identifier: MIT

///|
/// Remaining cost before promotion. A large slice may cross the
/// threshold by any amount. Never wrap the counter or undo a crossing.
pub fn remaining(
  before : UInt64,
  retired : UInt64,
) -> UInt64 where {
  proof_require: 0UL <= before &&
  before <= 0xffffffffffffffffUL &&
  0UL <= retired &&
  retired <= 0xffffffffffffffffUL,
  proof_ensure: after => {
    0UL <= after &&
    after <= before &&
    (after == 0UL) == (retired >= before) &&
    (retired >= before || after + retired == before)
  },
} {
  if retired >= before {
    0UL
  } else {
    before - retired
  }
}
