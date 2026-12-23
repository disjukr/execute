// SPDX-License-Identifier: MIT

///|
test "a stable generation has room for a strictly newer release" {
  assert_true(@bounds.stable_generation(0UL, 0UL))
  assert_false(@bounds.stable_generation(0UL, 2UL))
  assert_false(@bounds.stable_generation(1UL, 1UL))
  assert_true(
    @bounds.stable_generation(0xfffffffffffffffcUL, 0xfffffffffffffffcUL),
  )
  assert_false(
    @bounds.stable_generation(0xfffffffffffffffeUL, 0xfffffffffffffffeUL),
  )
  assert_false(
    @bounds.stable_generation(0xffffffffffffffffUL, 0xffffffffffffffffUL),
  )
}
