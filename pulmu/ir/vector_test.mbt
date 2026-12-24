// SPDX-License-Identifier: MIT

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
