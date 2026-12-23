// SPDX-License-Identifier: MIT

///|
test "all 8-bit carry and borrow combinations" {
  for a in 0..<256 {
    for b in 0..<256 {
      for c in 0..<2 {
        let x = a.to_uint64()
        let y = b.to_uint64()
        assert_eq(@flags.carry(x, y, 255UL, c == 1), a + b + c > 255)
        assert_eq(@flags.borrow(x, y, c == 1), a < b + c)
      }
    }
  }
}

///|
test "a 65th bit never needs to fit in a register" {
  let max = 0xffffffffffffffffUL
  assert_true(@flags.carry(0UL, max, max, true))
  assert_false(@flags.carry(max, 0UL, max, false))
  assert_true(@flags.borrow(max, max, true))
  assert_false(@flags.borrow(max, max - 1UL, true))
}
