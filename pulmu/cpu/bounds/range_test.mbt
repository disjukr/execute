// SPDX-License-Identifier: MIT

///|
test "endpoints at the largest address and mappings smaller than the access" {
  let max = 0xffffffffffffffffUL
  assert_true(@bounds.contains(max - 7UL, 8UL, max - 7UL, 8UL))
  assert_false(@bounds.contains(max - 7UL, 16UL, max - 6UL, 8UL))
  assert_false(@bounds.contains(max - 7UL, 16UL, 0UL, 4UL))
  assert_false(@bounds.contains(0UL, 3UL, 0UL, 4UL))
  assert_true(@bounds.contains(max, 1UL, max, 1UL))
}

///|
test "every page offset and common scalar and SIMD access width" {
  for w in [1, 2, 4, 8, 10, 16, 32, 64] {
    for i in 0..<4096 {
      let n = @bounds.first_span(i, w)
      assert_true(n > 0 && n <= w && i + n <= 4096)
      assert_eq(n == w, i + w <= 4096)
    }
  }
}
