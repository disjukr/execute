// SPDX-License-Identifier: MIT

///|
test "normal x87 register pairs use full exponent and precision controls" {
  let mut seed = 0x566d1b2afa43108dUL
  fn word() -> UInt64 {
    seed = seed * 6364136223846793005UL + 1442695040888963407UL
    seed
  }
  // Mix extreme and nearly cancelling inputs. Rare pseudo-denormals,
  // unsupported encodings and infinities must stay on the decoder.
  let exponents = [
    0UL, 1UL, 2UL, 15361UL, 16382UL, 16383UL, 16384UL, 17406UL, 32765UL, 32766UL,
    32767UL,
  ]
  for ctrl in 0..<4096 {
    for op in [ADD, SUB, MUL, DIV, SQRT] {
      let xh = (word() & 32768UL) |
        exponents[(word() >> 34).to_int() % exponents.length()]
      let yh = if ctrl % 4 == 0 {
        xh ^ 32768UL
      } else {
        (word() & 32768UL) |
        exponents[(word() >> 34).to_int() % exponents.length()]
      }
      let x = (if ctrl % 7 == 0 { 0UL } else { TOP }) | word()
      let y = if ctrl % 4 == 0 { x ^ (word() >> 59) } else { TOP | word() }
      let c = ctrl.to_uint64()
      let { lo, hi, .. } = x87_result(op, x, xh, y, yh, c)
      let { lo: expected, hi: status, } = precise(op, x, xh, y, yh, c)
      assert_eq(lo, expected)
      assert_eq(hi, status)
    }
  }
}
