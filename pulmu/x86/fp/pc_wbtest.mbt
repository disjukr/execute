// SPDX-License-Identifier: MIT

///|
fn check_pc(
  desc : Int32,
  x : UInt64,
  xh : UInt64,
  y : UInt64,
  yh : UInt64,
  ctrl : UInt64,
) -> Int32 raise {
  let { lo, hi, route, } = x87_result(desc, x, xh, y, yh, ctrl)
  let { lo: value, hi: flags, } = precise(desc, x, xh, y, yh, ctrl)
  assert_eq(lo, value)
  assert_eq(hi, flags)
  route
}

///|
test "mixed PC24 only rounds a binary64 result away from both kinds of boundary" {
  let add = code(ADD, EXT, F64, EXT)
  let mul = code(MUL, EXT, F64, EXT)
  let cw = 0x7fUL
  let one = 0x3ff0000000000000UL
  for sign in [0UL, 32768UL] {
    let e = 16383UL | sign
    let y = sign << 48
    // At 1 + 2^-24 +/- 2^-60 a binary64 operation would land on
    // the same tie from either side, with different PC24 answers.
    for b in [0x3e6ffffffffe0000UL, 0x3e70000000010000UL, 0x3c30000000000001UL] {
      assert_eq(check_pc(add, TOP, e, b | y, 0UL, cw), 7)
    }
    for b in [one + 1UL, one - 1UL, one + 0x10000001UL, one + 0xfffffffUL] {
      assert_eq(check_pc(mul, TOP, e, b, 0UL, cw), 14)
      assert_eq(check_pc(code(DIV, F64, EXT, EXT), b, 0UL, TOP, e, cw), 14)
      for control in [0x5fUL, 0x17fUL, 0x37fUL, 0x47fUL, 0x87fUL, 0xc7fUL] {
        assert_eq(check_pc(mul, TOP, e, b, 0UL, control), 5)
      }
    }
    for
      b in [
        1UL, 0x7ff0000000000000UL, 0x7ff0000000000001UL, 0x7ff8000000000000UL,
      ] {
      assert_eq(check_pc(mul, TOP, e, b, 0UL, cw), 7)
    }
    assert_eq(check_pc(mul, TOP | 1UL, e, one, 0UL, cw), 7)
    assert_eq(check_pc(mul, TOP, e, 0x3810000000000001UL, 0UL, cw), 7)
    assert_eq(check_pc(mul, TOP, e, 0x47f0000000000001UL, 0UL, cw), 7)
  }
}

///|
test "mixed PC24 preserves x87 exponents, signs, PE and C1" {
  let mut state = 0x93c76ed21UL
  fn bits() -> UInt64 {
    state = state * 6364136223846793005UL + 1442695040888963407UL
    state
  }
  for i in 0..<16000 {
    let x = TOP | (bits() << 11)
    let h = (bits() & 32768UL) | (16255UL + (bits() >> 56))
    let y = if i % 4 == 0 {
      bits()
    } else {
      (bits() & 0x800fffffffffffffUL) | ((895UL + (bits() >> 56)) << 52)
    }
    let k = [F64, EXT, I32, I16, F32][i % 5]
    let sig = if k == EXT { TOP | (y << 11) } else { y }
    let e = if k == EXT { 16383UL | ((y >> 48) & 32768UL) } else { 0UL }
    let op = ADD + (bits() >> 34).to_int() % 5
    ignore(check_pc(code(op, EXT, k, EXT), x, h, sig, e, 0x7fUL))
    ignore(check_pc(code(op, k, EXT, EXT), sig, e, x, h, 0x7fUL))
  }
}
