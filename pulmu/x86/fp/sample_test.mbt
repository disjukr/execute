// SPDX-License-Identifier: MIT

///|
test "nearest-even binary64 arithmetic agrees with the host on finite bit patterns" {
  let mut seed = 0x934f34e6a88af179UL
  for _ in 0..<12000 {
    seed = seed * 6364136223846793005UL + 1442695040888963407UL
    let a = seed
    seed = seed * 6364136223846793005UL + 1442695040888963407UL
    let b = seed
    if ((a >> 52) & 2047UL) == 2047UL || ((b >> 52) & 2047UL) == 2047UL {
      continue
    }
    let x = a.reinterpret_as_double()
    let y = b.reinterpret_as_double()
    for
      (op, expected) in [
        (@fp.ADD, x + y),
        (@fp.SUB, x - y),
        (@fp.MUL, x * y),
        (@fp.DIV, x / y),
        (@fp.SQRT, x.sqrt()),
      ] {
      if expected.is_nan() {
        continue
      }
      let code = @fp.code(op, @fp.F64, @fp.F64, @fp.F64, sse=true)
      let (result, _) = @fp.apply(code, a, 0UL, b, 0UL, 0x1f80UL)
      assert_eq(result, expected.reinterpret_as_uint64())
    }
  }
}
