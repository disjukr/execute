// SPDX-License-Identifier: MIT

///|
test "promotion consumes credit once even on an oversized slice" {
  let max = 0xffffffffffffffffUL
  assert_eq(@bounds.remaining(0UL, max), 0UL)
  assert_eq(@bounds.remaining(max, 0UL), max)
  assert_eq(@bounds.remaining(max, max - 1UL), 1UL)
  assert_eq(@bounds.remaining(max - 1UL, max), 0UL)
  assert_eq(@bounds.remaining(@bounds.remaining(15UL, 7UL), 8UL), 0UL)
}

///|
test "replay fits the visit and instruction budgets, including the final flag write" {
  let max = 0xffffffffffffffffUL
  assert_eq(@bounds.replay_limit(max, 1UL, 0UL), max)
  assert_eq(@bounds.replay_limit(max, max, 2UL), 1UL)
  assert_eq(@bounds.replay_limit(max, 2UL, 0UL), max >> 1)
  assert_eq(@bounds.replay_limit(15UL, 4UL, 2UL), 2UL)
  assert_eq(@bounds.replay_limit(15UL, 4UL, 5UL), 3UL)
  assert_eq(@bounds.induction_prefix(max, max), max - 1UL)
  assert_eq(@bounds.induction_prefix(0UL, max), 0UL)
  assert_eq(@bounds.induction_prefix(1UL, max), 0UL)
  assert_eq(@bounds.induction_prefix(max, 1UL), 0UL)
  assert_eq(@bounds.induction_prefix(7UL, 4UL), 3UL)
  assert_eq(@bounds.induction_prefix(4UL, 7UL), 3UL)
}
