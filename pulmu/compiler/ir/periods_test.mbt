// SPDX-License-Identifier: MIT

///|
test "PC intervals cover every entry and contain at least three repetitions" {
  assert_eq(@ir.periods([]), [])
  assert_eq(@ir.periods([0UL, 4]), [])
  assert_eq(@ir.periods([0UL, 0, 0]), [])
  assert_eq(@ir.periods([0UL, 12, 24]), [])
  assert_eq(@ir.periods([0UL, 3, 16, 20, 32, 35]), [])
  assert_eq(@ir.periods([1UL, 4, 17, 20, 33, 36]), [2])
  assert_eq(@ir.periods([0UL, 8, 16, 24, 32, 40]), [1, 2])
}
