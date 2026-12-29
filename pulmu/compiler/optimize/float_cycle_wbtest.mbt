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
  let joined = blocks.copy()
  joined.push(ssa_block(23UL, b"\x47\x5e\xc3", [0x105UL]))
  let two = float_cycle(joined, edges, limit=2).unwrap()
  assert_eq(two.counts, [19, 18])
  assert_eq(two.comparisons, 1)
  assert_true(two.flow is Fork(_, Guarded(_, _), Guarded(_, _)))
  // A saved dword in one arm must address the same word after
  // POP as the unmodified GPR on the other arm. A replacement
  // pointer with a different origin must not reuse that read.
  let saved = joined.copy()
  saved[4] = ssa_block(
    0x105UL,
    b"\x8b\x53\x04\x83\xc6\x04\x41\x39\xd1\x72\xf0",
    [0x100UL, 0x110UL],
  )
  let longer = edges.copy()
  longer[4] = { ..edges[4], retired: 18, }
  longer[5] = { ..edges[5], retired: 19, }
  saved[6] = ssa_block(23UL, b"\x53\x8b\xde\x5b\x5e\xc3", [0x105UL])
  let restored = float_cycle(saved, longer, limit=2).unwrap()
  assert_eq(restored.counts, [22, 19])
  assert_eq(restored.reused, two.reused + 1)
  saved[6] = ssa_block(23UL, b"\x53\x5b\x8b\xde\x5e\xc3", [0x105UL])
  let changed = float_cycle(saved, longer, limit=2).unwrap()
  assert_eq(changed.counts, [22, 19])
  assert_eq(changed.reused, two.reused)
  // JNZ sees a constant result after XOR. The selected continuation
  // is checked against the folded PC, even when no Select remains.
  let known = blocks.copy()
  known.append([
    ssa_block(23UL, b"\x31\xc0\x75\x04", [31UL, 27UL]),
    ssa_block(27UL, b"\x5e\xc3", [0x105UL]),
  ])
  assert_eq(float_cycle(known, edges, limit=3).unwrap().counts, [20, 18])
  known[6] = ssa_block(23UL, b"\x31\xc0\x74\x04", [31UL, 27UL])
  assert_eq(float_cycle(known, edges, limit=3).unwrap().counts, [18])
  // An invalid arm must not poison the primary graph's proof.
  joined[6] = ssa_block(23UL, b"\xd9\xe8\x5e\xc3", [0x105UL])
  assert_eq(float_cycle(joined, edges, limit=2).unwrap().counts, [18])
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
