// SPDX-License-Identifier: MIT

///|
test "PE32 return cycles preserve the private caller's transfer and reject incomplete paths" {
  let test_arg = ssa_block(0UL, b"\x8b\x44\x24\x04\x39\xf8\x75\x18", [32UL, 8UL])
  let ret = ssa_block(8UL, b"\xc7\x00\x78\x56\x34\x12\xc2\x04\x00", [])
  let caller = ssa_block(
    4096UL,
    b"\x8b\x6c\x24\x14\xff\x03\x8b\x0b\x89\x6b\x08\xeb\xec",
    [4089UL],
  )
  let call = ssa_block(4089UL, b"\x8d\x44\x24\x14\x50\xff\xd6", [])
  let blocks = [test_arg, ret, caller, call]
  let route : Array[@ir.LoopEdge] = [
    { transfer: Conditional, expected: 8UL, retired: 3, },
    { transfer: Return, expected: 4096UL, retired: 5, },
    { transfer: Direct, expected: 4089UL, retired: 10, },
    { transfer: Exit, expected: 0UL, retired: 13, },
  ]
  let pages = Map([])
  let cycle = return_cycle32(blocks, route, 2, pages, CS_LIMIT_GUARD).unwrap()
  assert_eq(cycle.count, 13)
  assert_eq(cycle.last, 4089UL)
  assert_eq(cycle.exits.length(), 2)
  let mut selects = 0
  for _, read in cycle.reads {
    selects += read.select.length()
  }
  // The output pointer could overwrite the return address, the
  // caller's local or the counter read by INC. The load after INC
  // sees the unconditional counter overwrite instead.
  assert_eq(selects, 3)
  let mut forwarded = 0
  for _, read in cycle.reads {
    if read.forwarded is Some(_) {
      assert_true(read.select.is_empty())
      forwarded += 1
    }
  }
  assert_eq(forwarded, 1)
  assert_true(return_cycle32(blocks, route, 0, pages, CS_LIMIT_GUARD) is None)
  assert_true(return_cycle32(blocks, route, 2, pages, 0) is None)
  // A direct call requires an actual snapshot of the callee.
  let direct = ssa_block(4089UL, b"\xe8\x42\xf0\xff\xff", [])
  blocks[3] = direct
  assert_true(return_cycle32(blocks, route, 2, pages, CS_LIMIT_GUARD) is None)
  // The next instruction must be the actual caller. A conditional
  // target or an observation alone cannot prove a cycle.
  let short = ssa_block(4089UL, b"\x50\xff\xd6", [])
  blocks[3] = short
  assert_true(return_cycle32(blocks, route, 2, pages, CS_LIMIT_GUARD) is None)
  blocks[3] = call
  blocks[0] = ssa_block(0UL, b"\x8b\x44\x24\x04\x11\xf8\x75\x18", [32UL, 8UL])
  assert_true(return_cycle32(blocks, route, 2, pages, CS_LIMIT_GUARD) is None)
  blocks[0] = test_arg
  blocks[1] = ssa_block(8UL, b"\xf0\xff\x00\xc2\x04\x00", [])
  assert_true(return_cycle32(blocks, route, 2, pages, CS_LIMIT_GUARD) is None)
}
