// SPDX-License-Identifier: MIT

///|
test "x87 retains the last significand bit of square root and division" {
  for
    (cw, r, rc, q, qc) in [
      (0x007fUL, 0xb504f30000000000UL, 0, 0xaaaaab0000000000UL, 512),
      (0x027fUL, 0xb504f333f9de6800UL, 512, 0xaaaaaaaaaaaaa800UL, 0),
      (0x037fUL, 0xb504f333f9de6484UL, 0, 0xaaaaaaaaaaaaaaabUL, 512),
      (0x0b7fUL, 0xb504f333f9de6485UL, 512, 0xaaaaaaaaaaaaaaabUL, 512),
      (0x0f7fUL, 0xb504f333f9de6484UL, 0, 0xaaaaaaaaaaaaaaaaUL, 0),
    ] {
    let sqrt = @fp.code(@fp.SQRT, @fp.I32, @fp.I32, @fp.EXT)
    let third = @fp.code(@fp.DIV, @fp.I32, @fp.I32, @fp.EXT)
    let (lo, meta) = @fp.apply(sqrt, 2UL, 0UL, 0UL, 0UL, cw)
    assert_eq(lo, r)
    assert_eq(meta, 0x3fffUL | ((32 + rc).to_uint64() << 16))
    let (lo, meta) = @fp.apply(third, 1UL, 0UL, 3UL, 0UL, cw)
    assert_eq(lo, q)
    assert_eq(meta, 0x3ffdUL | ((32 + qc).to_uint64() << 16))
  }
}

///|
test "SSE control selects directed rounding and gradual underflow" {
  let add = @fp.code(@fp.ADD, @fp.F32, @fp.F32, @fp.F32, sse=true)
  let mul = @fp.code(@fp.MUL, @fp.F32, @fp.F32, @fp.F32, sse=true)
  for (ctrl, expected) in [(0x1f80UL, 0x3f800000UL), (0x5f80UL, 0x3f800001UL)] {
    let (v, flags) = @fp.apply(add, 0x3f800000UL, 0UL, 0x33800000UL, 0UL, ctrl)
    assert_eq(v, expected)
    assert_eq(flags, 32UL << 16)
  }
  let (v, flags) = @fp.apply(
    mul, 0x7f7fffffUL, 0UL, 0x7f7fffffUL, 0UL, 0x1f80UL,
  )
  assert_eq(v, 0x7f800000UL)
  assert_eq(flags, 40UL << 16)
  let (v, flags) = @fp.apply(
    mul, 0x00800000UL, 0UL, 0x3f000000UL, 0UL, 0x1f80UL,
  )
  assert_eq(v, 0x00400000UL)
  assert_eq(flags, 0UL)
  let (v, flags) = @fp.apply(
    mul, 0x00800000UL, 0UL, 0x3f000000UL, 0UL, 0x9f80UL,
  )
  assert_eq(v, 0UL)
  assert_eq(flags, 48UL << 16)
}
