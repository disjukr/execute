// SPDX-License-Identifier: MIT

///|
test "intact vector words and same-input packed identities avoid lane operations" {
  for
    bytes in [
      b"\x66\x0f\x70\xc1\x4e", // pshufd xmm0, xmm1, 4e
       b"\x66\x0f\x6c\xc1", // punpcklqdq xmm0, xmm1
       b"\x66\x0f\x3a\x0f\xc1\x08", // palignr xmm0, xmm1, 8
       b"\x66\x0f\x76\xc0", // pcmpeqd xmm0, xmm0
       b"\x0f\x57\xc0", // xorps xmm0, xmm0
       b"\x66\x0f\xe0\xc0", // pavgb xmm0, xmm0
    ] {
    let step = @ir.Image::new(bytes, 0UL).step(0UL)
    assert_eq(step.next, bytes.length().to_uint64())
    for node in step.nodes {
      assert_false(node is (Shuffle(_, _, _, _, _) | Lanes(_, _, _, _)))
    }
  }
}

///|
test "SSE arithmetic, conversion, rounding and dot products share one status check per instruction" {
  for
    bytes in [
      b"\x66\x0f\x5e\xc1", b"\x66\x0f\x5b\xc1", b"\xf2\x0f\x7c\xc1", b"\x66\x0f\x3a\x08\xc1\x00",
      b"\x66\x0f\x3a\x40\xc1\xff",
    ] {
    let step = @ir.Image::new(bytes, 0UL).step(0UL)
    let mut traps = 0
    for node in step.nodes {
      if node is TrapIf(_, 19) {
        traps += 1
      }
    }
    assert_eq(traps, 1)
    let mut writes = 0
    for (slot, _) in step.writes {
      if slot == @ir.MXCSR {
        writes += 1
      }
    }
    assert_eq(writes, 1)
  }
}
