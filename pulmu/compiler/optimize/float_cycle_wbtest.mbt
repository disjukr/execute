// SPDX-License-Identifier: MIT

///|
test "full-cycle graph guards the stack return and all observed branches" {
  let first = ssa_block(0UL, b"\x56\xe8\x3a\x00\x00\x00", [64UL])
  let inner = ssa_block(64UL, b"\x8b\x44\x24\x04\xd9\x00\xc3", [6UL])
  let compare = ssa_block(
    6UL,
    b"\xd9\x54\x24\xfc\xd9\xe8\xde\xd9\xdf\xe0\xf6\xc4\x05\x7a\x02",
    [23UL, 21UL],
  )
  let outer = ssa_block(21UL, b"\x5e\xc3", [0x105UL])
  let latch = ssa_block(0x105UL, b"\x83\xc6\x04\x41\x39\xd1\x72\xf3", [
    0x100UL, 0x10dUL,
  ])
  let back = ssa_block(0x100UL, b"\xe8\xfb\xfe\xff\xff", [0UL])
  let blocks = [first, inner, compare, outer, latch, back]
  let edges : Array[@ir.LoopEdge] = [
    { transfer: Direct, expected: 64UL, retired: 2, },
    { transfer: Return, expected: 6UL, retired: 5, },
    { transfer: Conditional, expected: 21UL, retired: 11, },
    { transfer: Return, expected: 0x105UL, retired: 13, },
    { transfer: Conditional, expected: 0x100UL, retired: 17, },
    { transfer: Direct, expected: 0UL, retired: 18, },
  ]
  let plan = float_cycle(blocks, edges).unwrap()
  assert_eq(plan.counts, [18])
  assert_eq(plan.comparisons, 1)
  assert_true(plan.forwarded >= 3)
  assert_true(plan.prefix.unwrap().guards.length() >= 3)
  assert_true(plan.outputs.any(o => o.target is Word(_, 0)))
  assert_true(plan.outputs.any(o => o.target is Word(_, -8)))
  // Broken edge evidence cannot be used to admit the graph.
  for i, e in edges {
    let bad = edges.copy()
    bad[i] = { ..e, retired: e.retired + 1, }
    assert_true(float_cycle(blocks, bad) is None)
    bad[i] = { ..e, expected: e.expected + 1UL, }
    assert_true(float_cycle(blocks, bad) is None)
  }
  // A partial overlap cannot forward the saved pointer.
  let bad = blocks.copy()
  bad[1] = ssa_block(64UL, b"\x8b\x44\x24\x05\xd9\x00\xc3", [6UL])
  assert_true(float_cycle(bad, edges) is None)
}
