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

///|
/// A repeated block needs a complete instruction budget and may consume
/// at most the visits left before JIT promotion. Zero disables promotion.
#inline
pub fn replay_limit(
  budget : UInt64,
  size : UInt64,
  credit : UInt64,
) -> UInt64 where {
  proof_require: size > 0UL &&
  budget >= size &&
  budget <= 0xffffffffffffffffUL &&
  credit >= 0UL,
  proof_ensure: n => {
    n > 0UL &&
    n * size <= budget &&
    (credit == 0UL || n <= credit) &&
    (n == credit || (n + 1UL) * size > budget)
  },
} {
  let room = budget / size
  if credit != 0UL && room > credit {
    credit
  } else {
    room
  }
}

///|
/// Reserve one iteration for the regular interpreter to reconstruct
/// flags. A zero counter can wrap on DEC, so replay that step as well.
#inline
pub fn induction_prefix(
  counter : UInt64,
  limit : UInt64,
) -> UInt64 where {
  proof_require: counter >= 0UL &&
  limit > 0UL &&
  counter <= 0xffffffffffffffffUL &&
  limit <= 0xffffffffffffffffUL,
  proof_ensure: n => {
    n >= 0UL &&
    n + 1UL <= limit &&
    (
      (counter == 0UL && n == 0UL) ||
      (n + 1UL <= counter && (n + 1UL == counter || n + 1UL == limit))
    )
  },
} {
  let count = if counter < limit { counter } else { limit }
  if count <= 1UL {
    0UL
  } else {
    count - 1UL
  }
}
