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

///|
test "PE32 helper branches save two distinct prefixes through a forward jump" {
  let blocks = [
    ssa_block(0UL, b"\x51\x52\xe8\x19\x00\x00\x00", [32UL, 7UL]),
    ssa_block(7UL, b"\x01\xc3\x49\x75\xf4", [0UL, 12UL]),
    ssa_block(32UL, b"\x8b\x44\x24\x04\x85\xc0\x74\x10", [56UL, 40UL]),
    ssa_block(40UL, b"\x8b\x54\x24\x08\x83\xfa\x02\x76\x0f", [64UL, 49UL]),
    ssa_block(49UL, b"\x01\xd0\x89\x07\xeb\x11", [72UL]),
    ssa_block(72UL, b"\xc2\x08\x00", []),
  ]
  let labels = Map([])
  for i, b in blocks {
    labels[b.pc] = i
  }
  let chain = private_calls32(blocks, labels)[0]
  assert_true(chain.repeat)
  assert_eq(chain.order, [0, 2, 3, 4, 5, 1])
  assert_eq(chain.path.count, 16)
  assert_eq(chain.path.exits.length(), 2)
  for _, exit in chain.path.exits {
    assert_eq(exit.stores, 3)
    assert_eq(exit.retired, if exit.pc == 32UL { 6 } else { 9 })
  }
  // A saved frame pointer is another prefix store.
  blocks[2] = ssa_block(32UL, b"\x55\x89\xe5\x40\x85\xc0\x74\x10", [56UL, 40UL])
  blocks[5] = ssa_block(72UL, b"\x5d\xc2\x08\x00", [])
  let framed = private_calls32(blocks, labels)[0]
  assert_eq(framed.path.exits.length(), 2)
  for _, exit in framed.path.exits {
    assert_eq(exit.stores, 4)
  }
  blocks[5] = ssa_block(72UL, b"\xc2\x08\x00", [])
  // Branches with an update and backedges inside the helper stay scalar.
  blocks[2] = ssa_block(32UL, b"\x89\x47\x08\x40\x85\xc0\x74\x10", [56UL, 40UL])
  assert_true(private_calls32(blocks, labels).is_empty())
  blocks[2] = ssa_block(32UL, b"\x8b\x44\x24\x04\x85\xc0\x74\xf8", [32UL, 40UL])
  assert_true(private_calls32(blocks, labels).is_empty())
}

///|
test "PE32 external call plans must end at the call that owns the continuation" {
  let blocks = [
    ssa_block(0UL, b"\x8b\x16\x01\xd0\x50\xe8\xf6\x0f\x00\x00", [4096UL, 10UL]),
    ssa_block(10UL, b"\x8b\x03\x85\xc0\x74\x10", [32UL, 16UL]),
    ssa_block(16UL, b"\x40\x89\x03\x49\xeb\xea", [0UL]),
    ssa_block(32UL, b"\x31\xc0\xeb\x7c", [160UL]),
  ]
  let labels = Map([])
  for i, b in blocks {
    labels[b.pc] = i
  }
  let plans = private_calls32(blocks, labels)
  assert_eq(plans.length(), 1)
  let chain = plans[1]
  assert_eq(chain.order, [1, 2, 0])
  assert_eq(chain.path.last, 0UL)
  assert_eq(chain.path.count, 11)
  assert_false(chain.repeat)
  assert_true(chain.path.exits.is_empty())
  // A path into another arm or an indirect CALL is insufficient.
  blocks[2] = ssa_block(16UL, b"\x40\x89\x03\x49\xeb\x0a", [32UL])
  assert_true(private_calls32(blocks, labels).is_empty())
  blocks[2] = ssa_block(16UL, b"\x40\x89\x03\x49\xeb\xea", [0UL])
  blocks[0] = ssa_block(0UL, b"\x8b\x16\x01\xd0\x50\xff\xd0", [])
  assert_true(private_calls32(blocks, labels).is_empty())
}

///|
test "PE32 call chains prefer a complete loop and permit repeated sibling callees" {
  let head = ssa_block(0UL, b"\xff\x76\x04\xe8\x18\x00\x00\x00", [32UL, 8UL])
  let end = ssa_block(8UL, b"\x01\xc3\x49\x75\xf3", [0UL, 13UL])
  let pair = ssa_block(32UL, b"\x50\xe8\x3a\x00\x00\x00", [96UL, 38UL])
  let again = ssa_block(38UL, b"\x01\xc3\x53\xe8\x32\x00\x00\x00", [96UL, 46UL])
  let ret = ssa_block(46UL, b"\x8b\x06\xc2\x04\x00", [])
  let helper = ssa_block(96UL, b"\x8b\x44\x24\x04\x83\xc0\x07\xc2\x04\x00", [])
  let blocks = [helper, pair, again, ret, end, head]
  let labels = Map([])
  for i, b in blocks {
    labels[b.pc] = i
  }
  let plans = private_calls32(blocks, labels)
  assert_eq(plans.length(), 1)
  let cycle = plans[5]
  assert_true(cycle.repeat)
  assert_eq(cycle.order, [5, 1, 0, 2, 0, 3, 4])
  assert_eq(cycle.path.count, 18)
  assert_true(cycle.path.exits.is_empty())
  // The inner function remains profitable with no outer caller.
  labels.remove(0UL)
  let inner = private_calls32(blocks, labels)
  assert_eq(inner.length(), 1)
  assert_false(inner[1].repeat)
  assert_eq(inner[1].order, [1, 0, 2, 0, 3])
  // An unavailable continuation, a recursive call and a locked
  // helper all require the original scalar path.
  labels.remove(46UL)
  assert_true(private_calls32(blocks, labels).is_empty())
  labels[46UL] = 3
  blocks[0] = ssa_block(96UL, b"\xe8\xbb\xff\xff\xff", [32UL, 101UL])
  assert_true(private_calls32(blocks, labels).is_empty())
  blocks[0] = ssa_block(96UL, b"\xf0\xff\x06\xc2\x04\x00", [])
  assert_true(private_calls32(blocks, labels).is_empty())
}
