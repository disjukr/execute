// SPDX-License-Identifier: MIT

///|
test "loop body forwards a covered high word and rejects a partial overlap" {
  let suffix = b"\x41\x0f\xbf\x04\x4a\x0f\x57\xc0\xf3\x0f\x2a\xc0\xf3\x0f\x59\xc1\xf3\x0f\x11\x03\x48\x83\xc3\x04\x83\xed\x01\x75\xda"
  let good = b"\x48\x8b\x06\x48\x01\x07\x8b\x4f\x04" + suffix
  let block = ssa_block(0UL, good, [0UL, 38UL], long_mode=true)
  let plan = loop_body(block).unwrap()
  assert_eq(plan.count, 11)
  assert_eq(plan.spans.length(), 3)
  assert_eq(plan.forwarded, 1)
  assert_eq(plan.eliminated, 0)
  // Increment, original accumulator and indexed signed sample.
  assert_eq(plan.reads.length(), 3)
  assert_eq(plan.stores.length(), 2)
  assert_eq(plan.guards, [@ir.XMM + 2])
  assert_false(plan.writes.any(p => p.0 == @ir.MXCSR))
  let partial = b"\x48\x8b\x06\x48\x01\x07\x8b\x4f\x06" + suffix
  let other = ssa_block(0UL, partial, [0UL, 38UL], long_mode=true)
  assert_true(loop_body(other) is None)
  assert_true(loop_body({ ..block, successors: [38UL], }) is None)
}

///|
test "loop body rejects excessive exponent ranges and unsupported SSE exceptions" {
  let before = b"\x48\x8b\x06\x48\x01\x07\x8b\x4f\x04\x41\x0f\xbf\x04\x4a\x0f\x57\xc0\xf3\x0f\x2a\xc0"
  for
    tail in [
      b"\xf3\x0f\x5e\xc1\xf3\x0f\x11\x03\x48\x83\xc3\x04\x83\xed\x01\x75\xda", b"\xf3\x0f\x59\xc1\xf3\x0f\x59\xc1\xf3\x0f\x59\xc1\xf3\x0f\x11\x03\x48\x83\xc3\x04\x83\xed\x01\x75\xd2",
    ] {
    let bytes = before + tail
    let b = ssa_block(
      0UL,
      bytes,
      [0UL, bytes.length().to_uint64()],
      long_mode=true,
    )
    assert_true(loop_body(b) is None)
  }
}
