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
      for control in [0x47fUL, 0x87fUL, 0xc7fUL] {
        assert_eq(check_pc(mul, TOP, e, b, 0UL, control), 14)
      }
      for control in [0x5fUL, 0x17fUL, 0x37fUL, 0x45fUL, 0x85fUL, 0xc5fUL] {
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
    for ctrl in [0x7fUL, 0x47fUL, 0x87fUL, 0xc7fUL] {
      ignore(check_pc(code(op, EXT, k, EXT), x, h, sig, e, ctrl))
      ignore(check_pc(code(op, k, EXT, EXT), sig, e, x, h, ctrl))
    }
  }
}

///|
test "directed PC24 handles both signs, endpoints, ties and cancellation" {
  let one = 0x3f800000UL
  let max = 0x7f7fffffUL
  let add = code(ADD, F32, F32, EXT)
  let div = code(DIV, F32, F32, EXT)
  let min = 0x00800000UL
  // A non-extended destination must still use its own encoding.
  for kind in [F32, F64] {
    for ctrl in [0x7fUL, 0xc7fUL] {
      assert_eq(
        check_pc(code(ADD, F32, F32, kind), one, 0UL, one, 0UL, ctrl),
        5,
      )
    }
  }
  for sign in [0UL, 0x80000000UL] {
    for ctrl in [0x47fUL, 0x87fUL, 0xc7fUL] {
      // The nearest endpoint is the largest binary32, but the
      // next larger magnitude requires another exponent bit.
      let grow = if sign != 0UL { ctrl == 0x47fUL } else { ctrl == 0x87fUL }
      let route = check_pc(add, max | sign, 0UL, one | sign, 0UL, ctrl)
      assert_eq(route, if grow { 8 } else { 6 })
      assert_eq(check_pc(div, one | sign, 0UL, 0x40400000UL, 0UL, ctrl), 6)
      for k in [0UL, min, one, one + 1UL, max] {
        let x = k | sign
        let opposite = x ^ 0x80000000UL
        ignore(check_pc(add, x, 0UL, opposite, 0UL, ctrl))
        for y in [0UL, min, min + 1UL, 0x33800000UL, one, one + 1UL, max] {
          for op in [ADD, SUB, MUL, DIV, SQRT] {
            let desc = code(op, F32, F32, EXT)
            ignore(check_pc(desc, x, 0UL, y, 0UL, ctrl))
            ignore(check_pc(desc, x, 0UL, y | 0x80000000UL, 0UL, ctrl))
          }
        }
      }
    }
  }
}

///|
test "PC53 captures product residuals hidden by rounding the inverse" {
  let values = [
    0UL,
    TOP,
    1UL,
    0x000fffffffffffffUL,
    0x0010000000000000UL,
    0x0010000000000001UL,
    0x3c90000000000000UL,
    0x3ca0000000000000UL,
    0x3fefffffffffffffUL,
    0x3ff0000000000000UL,
    0x3ff0000000000001UL,
    0x3ff0000000000002UL,
    0x3ff8000000000000UL,
    0x3fffffffffffffffUL,
    0xbff0000000000001UL,
    0x4000000000000000UL,
    0x4008000000000000UL,
    0x7fefffffffffffffUL,
    0x7ff0000000000000UL,
    0x7ff0000000000001UL,
    0x7ff8000000000000UL,
  ]
  let cw = 0x27fUL
  // 1/3 rounded back through *3 is 1, yet PE is set. The
  // adjacent quotients also exercise opposite signs of C1.
  for op in [ADD, SUB, MUL, DIV, SQRT] {
    let desc = code(op, F64, F64, EXT)
    for x in values {
      for y in values {
        ignore(check_pc(desc, x, 0UL, y, 0UL, cw))
      }
    }
    assert_eq(
      check_pc(desc, 0x3ff0000000000001UL, 0UL, 0x4008000000000000UL, 0UL, cw),
      15,
    )
    for control in [0x25fUL, 0x67fUL, 0xa7fUL, 0xe7fUL] {
      assert_eq(
        check_pc(
          desc, 0x3ff0000000000001UL, 0UL, 0x4008000000000000UL, 0UL, control,
        ),
        5,
      )
    }
  }
  let third = x87_result(
    code(DIV, EXT, F64, EXT),
    TOP,
    16383UL,
    0x4008000000000000UL,
    0UL,
    cw,
  )
  assert_eq(third.route, 15)
  assert_eq(third.hi >> 16, INEXACT.to_uint64())
  assert_eq(check_pc(MUL, TOP | 1UL, 16383UL, TOP, 16383UL, cw), 5)
}

///|
test "PC53 matches extended arithmetic across signs and exponent gaps" {
  let mut seed = 0xc7bb0792ec2da11bUL
  fn bits() -> UInt64 {
    seed = seed * 6364136223846793005UL + 1442695040888963407UL
    seed
  }
  for i in 0..<12000 {
    let x = TOP | (bits() << 11)
    let y = TOP | (bits() << 11)
    let e = 15361UL + (bits() >> 32) % 2046UL
    let h = (bits() & 32768UL) | e
    let f = (bits() & 32768UL) |
      (if i % 2 == 0 {
        e - 58UL + (bits() >> 58)
      } else {
        15361UL + (bits() >> 32) % 2046UL
      })
    for op in [ADD, SUB, MUL, DIV, SQRT] {
      ignore(check_pc(op, x, h, y, f, 0x27fUL))
    }
    let n = bits()
    ignore(check_pc(code(DIV, EXT, I32, EXT), x, h, n, 0UL, 0x27fUL))
    ignore(check_pc(code(MUL, F32, EXT, EXT), n, 0UL, y, f, 0x27fUL))
  }
}
