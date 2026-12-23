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
