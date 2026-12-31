// SPDX-License-Identifier: MIT

///|
test "PE32 branch trips bound both arms and reject non-speculative effects" {
  let blocks = [
    ssa_block(0UL, b"\x0f\xb6\x1e\x84\xdb\x78\x11", [24UL, 7UL]),
    ssa_block(7UL, b"\xf6\xc3\x01\x75\x04", [16UL, 12UL]),
    ssa_block(12UL, b"\x29\xd8\xeb\x0f", [31UL]),
    ssa_block(16UL, b"\x8d\x54\x1b\x01\x31\xd0\xeb\x07", [31UL]),
    ssa_block(24UL, b"\x89\xda\xc1\xea\x03\x01\xd0", [31UL]),
    ssa_block(31UL, b"\x01\xc3\x89\x1f\x46\x83\xc7\x04\x83\xe9\x01\x75\xd4", [
      0UL, 44UL,
    ]),
  ]
  let labels = Map([])
  for i, b in blocks {
    labels[b.pc] = i
  }
  let plan = private_branches32(blocks, labels, true)[0]
  assert_eq(plan.budget, 14)
  assert_eq(plan.votes.length(), 6)
  assert_eq(plan.step.stores.length(), 1)
  assert_true(plan.flags is Some(_))
  assert_true(private_branches32(blocks, labels, false)[0].votes.is_empty())
  // INC/DEC preserve a carry that may need separate live inputs.
  blocks[5] = ssa_block(31UL, b"\x01\xc3\x89\x1f\x46\x83\xc7\x04\x49\x75\xd6", [
    0UL, 42UL,
  ])
  assert_true(private_branches32(blocks, labels, true)[0].flags is Some(_))
  let even = blocks[2]
  for op in [b"\x8b\x02", b"\x89\x02", b"\xf7\xf2"] {
    // A conditional load, store or DIV can fault on the skipped arm.
    blocks[2] = ssa_block(12UL, op + b"\xeb\x0f", [31UL])
    assert_true(private_branches32(blocks, labels, true).is_empty())
  }
  blocks[2] = ssa_block(12UL, b"\x29\xd8\xeb\xf0", [0UL])
  assert_true(private_branches32(blocks, labels, true).is_empty())
  blocks[2] = even
  // Removing TEST makes JS depend on incoming, possibly deferred SF.
  blocks[0] = ssa_block(0UL, b"\x0f\xb6\x1e\x90\x90\x78\x11", [24UL, 7UL])
  assert_true(private_branches32(blocks, labels, true).is_empty())
}
