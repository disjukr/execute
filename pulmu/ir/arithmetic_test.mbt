// SPDX-License-Identifier: MIT

///|
test "all byte operations agree with signed range and low nibble arithmetic" {
  for a in 0..<256 {
    let x = a.to_uint64()
    let sx = if a < 128 { a } else { a - 256 }
    for b in 0..<256 {
      let y = b.to_uint64()
      let sy = if b < 128 { b } else { b - 256 }
      for c in 0..<2 {
        let sum = ((a + b + c) & 255).to_uint64()
        let diff = ((a - b - c) & 255).to_uint64()
        let add = sx + sy + c
        let sub = sx - sy - c
        assert_eq(
          @ir.overflow(x, y, sum, 7, false) != 0UL,
          add < -128 || add > 127,
        )
        assert_eq(
          @ir.overflow(x, y, diff, 7, true) != 0UL,
          sub < -128 || sub > 127,
        )
        assert_eq(@ir.auxiliary(x, y, sum) != 0UL, (a & 15) + (b & 15) + c > 15)
        assert_eq(@ir.auxiliary(x, y, diff) != 0UL, (a & 15) < (b & 15) + c)
        if c == 0 {
          assert_eq(sum < x, a + b > 255)
        }
      }
    }
  }
}
