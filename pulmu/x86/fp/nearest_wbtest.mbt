// SPDX-License-Identifier: MIT

///|
fn check_sticky(
  desc : Int32,
  a : UInt64,
  b : UInt64,
  control : UInt64,
  result : UInt64,
  flags : UInt64,
) -> Unit raise {
  // Setting the sticky bit does not change the precise result. The
  // shortcut may only omit a precision exception that is masked.
  let fast = sticky_result(desc, a, b, control | 0x20UL)
  if fast != 0xffffffffffffffffUL {
    assert_eq(control & 0x7000UL, 0x1000UL)
    assert_eq(fast, result)
    assert_true(flags == 0UL || flags == INEXACT.to_uint64() << 16)
  }
}

///|
test "binary64 arithmetic and conversions match complete exception metadata" {
  let operations = [
    code(COPY, F32, F32, F64, sse=true),
    code(COPY, F64, F64, F32, sse=true),
    code(ADD, F64, F64, F64, sse=true),
    code(SUB, F64, F64, F64, sse=true),
    code(MUL, F64, F64, F64, sse=true),
    code(DIV, F64, F64, F64, sse=true),
    code(SQRT, F64, F64, F64, sse=true),
  ]
  fn check(a : UInt64, b : UInt64, control : UInt64) -> Unit raise {
    for desc in operations {
      let (lo, flags) = apply(desc, a, 0UL, b, 0UL, control)
      let { lo: ref_lo, hi: ref_flags, } = precise(
        desc, a, 0UL, b, 0UL, control,
      )
      assert_eq(lo, ref_lo)
      assert_eq(flags, ref_flags)
      check_sticky(desc, a, b, control, ref_lo, ref_flags)
    }
  }
  let cases : Array[UInt64] = [
    0UL, 0x8000000000000000UL, 1UL, 0x000fffffffffffffUL, 0x0010000000000000UL, 0x0010000000000001UL,
    0x0020000000000000UL, 0x3690000000000000UL, 0x380ffffff0000000UL, 0x3810000000000000UL,
    0x3810000020000000UL, 0x3ca0000000000000UL, 0x3fefffffffffffffUL, 0x3ff0000000000000UL,
    0x3ff0000000000001UL, 0x3ff0000004000000UL, 0x3ff0000010000000UL, 0x3ff8000000000000UL,
    0x3fffffffffffffffUL, 0xbff0000000000000UL, 0x4000000000000000UL, 0x4008000000000000UL,
    0x47efffffe0000000UL, 0x7fefffffffffffffUL, 0x7ff0000000000000UL, 0xfff0000000000000UL,
    0x7ff0000000000123UL, 0xfff8100000000123UL,
  ]
  for control in [0UL, 0x1f80UL, 0x9fc0UL, 0x3f80UL, 0x5f80UL, 0x7f80UL] {
    for a in cases {
      for b in cases {
        check(a, b, control)
      }
    }
  }
  let mut seed = 0x56395dcad636471aUL
  for i in 0..<24000 {
    seed = seed * 6364136223846793005UL + 1442695040888963407UL
    let a = seed
    seed = seed * 6364136223846793005UL + 1442695040888963407UL
    check(a, seed, 0x1f80UL)
    // Include exact products with just enough trailing zero bits in
    // both mantissas and their inexact neighbours.
    let n = i % 53
    check(
      a & (0xffffffffffffffffUL << n),
      seed & (0xffffffffffffffffUL << (51 + i % 4 - n).abs()),
      0x1f80UL,
    )
  }
}

///|
test "SSE integer conversions preserve sign, rounding, high garbage and precision flags" {
  for
    desc in [
      code(COPY, I32, I32, F32, sse=true),
      code(COPY, I32, I32, F64, sse=true),
      code(COPY, I64, I64, F32, sse=true),
    ] {
    for
      x in [
        0UL, 1UL, 0x1000000UL, 0x1000001UL, 0x7fffffffUL, 0x80000000UL, 0xffffffffUL,
        0xaaaaaaaaffffffffUL, 0xffffffffff000001UL, 0xffffffff80000000UL, 0x7fffffffffffffffUL,
        0x8000000000000000UL,
      ] {
      for ctrl in [0UL, 0x1f80UL, 0x3f80UL, 0x5f80UL, 0x7f80UL] {
        let (lo, status) = apply(desc, x, 0UL, 0UL, 0UL, ctrl)
        let { lo: value, hi: flags, } = precise(desc, x, 0UL, 0UL, 0UL, ctrl)
        assert_eq(lo, value)
        assert_eq(status, flags)
      }
    }
  }
}

///|
test "binary32 shortcut agrees with full results and sticky exceptions" {
  fn check(a : UInt64, b : UInt64, control : UInt64) -> Unit raise {
    for op in [ADD, SUB, MUL, DIV, SQRT] {
      let desc = code(op, F32, F32, F32, sse=true)
      let (lo, flags) = apply(desc, a, 0UL, b, 0UL, control)
      let { lo: ref_lo, hi: ref_flags, } = precise(
        desc, a, 0UL, b, 0UL, control,
      )
      assert_eq(lo, ref_lo)
      assert_eq(flags, ref_flags)
      check_sticky(desc, a, b, control, ref_lo, ref_flags)
    }
  }
  let cases : Array[UInt64] = [
    0UL, 0x80000000UL, 1UL, 0x007fffffUL, 0x00800000UL, 0x00800001UL, 0x01000000UL,
    0x33800000UL, 0x33ffffffUL, 0x3f800000UL, 0x3f800001UL, 0xbf800000UL, 0x3f7fffffUL,
    0x40000000UL, 0x40400000UL, 0x7f7fffffUL, 0x7f800000UL, 0xff800000UL, 0x7f800123UL,
    0xffc12345UL,
  ]
  for control in [0UL, 0x1f80UL, 0x9fc0UL, 0x3f80UL, 0x5f80UL, 0x7f80UL] {
    for a in cases {
      for b in cases {
        check(a, b, control)
      }
    }
  }
  let mut seed = 0x56395dcad636471aUL
  for _ in 0..<24000 {
    seed = seed * 6364136223846793005UL + 1442695040888963407UL
    check(seed >> 32, seed & 0xffffffffUL, 0x1f80UL)
  }
}
