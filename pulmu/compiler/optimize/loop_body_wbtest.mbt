// SPDX-License-Identifier: MIT

///|
test "the loop body retains separate strides without giving the byte walk a mixed plan" {
  let code = b"\x0f\xbf\x06\x0f\xbf\x56\x02\x01\xd0\x0f\x57\xc0\xf3\x0f\x2a\xc0\xf3\x0f\x11\x07\x48\x83\xc6\x0c\x48\x83\xc7\x04\xff\xc9\x75\xe0"
  let head = ssa_block(0UL, code, [0UL, 32UL], long_mode=true)
  assert_true(array_walk(head.steps, partial=true) is None)
  let body = loop_body(head).unwrap()
  assert_eq(body.count, 10)
  assert_eq(body.spans.map(s => s.stride), [12, 4])
  assert_eq(body.reads.length(), 2)
  assert_eq(body.stores.length(), 1)
}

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
  assert_true(loop_body(other, fields=true, carry=true) is None)
  // A low dword precedes the read/modify/write of the same whole
  // word. Keep the original low bits as well as the next position.
  let prefix = b"\x44\x8b\x07\x48\x8b\x06\x48\x01\x07\x8b\x4f\x04"
  let tail = b"\x41\x0f\xbf\x04\x4a\x0f\x57\xc0\xf3\x0f\x2a\xc0\xf3\x0f\x59\xc1\xf3\x0f\x11\x03\x48\x83\xc3\x04\x83\xed\x01\x75\xd7"
  let mix = ssa_block(0UL, prefix + tail, [0UL, 41UL], long_mode=true)
  let merged = loop_body(mix, fields=true, carry=true).unwrap()
  assert_eq(merged.reads.length(), 3)
  assert_eq(merged.reused, 1)
  assert_eq(merged.forwarded, 1)
  assert_eq(merged.cells.length(), 2)
  let mut updates = 0
  for _, cell in merged.cells {
    assert_eq(cell.bytes, 8)
    if cell.next is Some(_) {
      updates += 1
    }
  }
  assert_eq(updates, 1)
  assert_true(loop_body({ ..block, successors: [38UL], }) is None)
}

///|
test "split SSA keeps both public suffixes and declines an unproved header" {
  let code = b"\x48\x8b\x06\x48\x01\x07\x8b\x4f\x04\x41\x0f\xbf\x04\x4a\x0f\x57\xc0\xf3\x0f\x2a\xc0\xf3\x0f\x59\xc1\xf3\x0f\x11\x03\x48\x83\xc3\x04\x83\xed\x01\x75\xda"
  let image = @ir.Image::new(code, 0x2000UL, long_mode=true)
  let input = @cfg.discover(image, [0x2019UL, 0x2000UL, 0x2003UL], follow=false)
  let (blocks, bodies) = close_loop_bodies(input)
  assert_eq(bodies.length(), 1)
  assert_eq(bodies[1].count, 11)
  assert_eq(bodies[1].forwarded, 1)
  assert_eq(blocks[1].steps.length(), 11)
  assert_eq(blocks[1].successors, input[0].successors)
  assert_eq(input[1].steps.length(), 1)
  assert_eq(blocks[0].steps.length(), 4)
  assert_eq(blocks[2].steps.length(), 6)
  assert_true(blocks.all(b => b.root))
  let bad = input.copy()
  bad[1] = { ..input[1], successors: [0x2019UL], }
  let (original, rejected) = close_loop_bodies(bad)
  assert_true(rejected.is_empty())
  assert_eq(original[1].steps.length(), 1)
  let div = b"\x48\x8b\x06\x48\x01\x07\x8b\x4f\x04\x41\x0f\xbf\x04\x4a\x0f\x57\xc0\xf3\x0f\x2a\xc0\xf3\x0f\x5e\xc1\xf3\x0f\x11\x03\x48\x83\xc3\x04\x83\xed\x01\x75\xda"
  let precise = @cfg.discover(
    @ir.Image::new(div, 0x2000UL, long_mode=true),
    [0x2000UL, 0x2003UL, 0x2019UL],
    follow=false,
  )
  let (fallback, unproved) = close_loop_bodies(precise)
  assert_true(unproved.is_empty())
  assert_eq(fallback[0].steps.length(), 1)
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
