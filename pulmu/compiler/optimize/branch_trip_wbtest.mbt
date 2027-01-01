// SPDX-License-Identifier: MIT

///|
test "PE32 early exits require a complete guarded backedge before committing a walk" {
  let load = ssa_block(0UL, b"\x8b\x76\x10", [3UL])
  let check = ssa_block(3UL, b"\x85\xf6\x74\x04", [11UL, 7UL])
  let latch = ssa_block(7UL, b"\x39\xde\x75\xf5", [0UL, 11UL])
  fn plans(
    blocks : Array[@cfg.Block],
    observe : Bool,
  ) -> Map[Int32, BranchTrip] {
    let labels = Map([])
    for index, b in blocks {
      labels[b.pc] = index
    }
    private_branches32(blocks, labels, observe)
  }

  // The header may consist of a single MOV if the first node skips it.
  let blocks = [load, check, latch]
  let split = plans(blocks, true)[0]
  assert_eq(split.budget, 5)
  assert_true(split.votes.is_empty())
  assert_true(
    split.fixed is Some([(0, 1UL), (1, 0x100000001UL), (2, 0x200000001UL)]),
  )
  assert_true(plans(blocks, false)[0].fixed is Some([]))
  let head = ssa_block(0UL, b"\x8b\x76\x10\x85\xf6\x74\x04", [11UL, 7UL])
  let joined = plans([head, latch], true)[0]
  assert_eq(joined.budget, 5)
  assert_true(joined.fixed is Some([(0, 0x100000001UL), (1, 0x200000001UL)]))

  // Testing the *pointee* on the non-null arm can fault. Never
  // speculate that load or the flags from an untaken branch.
  let read = ssa_block(7UL, b"\x3b\x1e\x75\xf5", [0UL, 11UL])
  assert_true(plans([load, check, read], true).is_empty())
  let flags = ssa_block(3UL, b"\x90\x90\x74\x04", [11UL, 7UL])
  assert_true(plans([load, flags, latch], true).is_empty())
}

///|
test "PE32 guarded latches move only stable probes above ordered updates" {
  let head = ssa_block(0UL, b"\x8b\x06\x3b\x46\x04\x73\x10", [23UL, 7UL])
  let copy = b"\x0f\xb6\x54\x06\x10\x88\x17"
  let tail = b"\x01\x56\x08\x47\x49\x75\xe9"
  let body = ssa_block(7UL, copy + b"\xff\x06" + tail, [0UL, 23UL])
  let labels = Map([(0UL, 0), (7UL, 1)])
  let plan = private_branches32([head, body], labels, true)[0]
  let u = plan.updates.unwrap()
  assert_eq(plan.budget, 10)
  assert_true(plan.fixed is Some([(0, 0x100000001UL), (1, 0x200000001UL)]))
  assert_true(plan.step.nodes[u.first - @ir.SLOTS] is Check(_, 1, false, false))
  assert_true(!u.fixed[plan.step.stores[0].address])
  assert_true(u.fixed[plan.step.stores[1].address])
  assert_true(u.fixed[plan.step.stores[2].address])
  for i, node in plan.step.nodes {
    if node is Load(_, _, _) {
      assert_false(u.fixed[@ir.SLOTS + i])
    }
  }
  // A memory XCHG carries an implicit barrier. A faulting operation
  // or a fourth pending store also needs the ordinary path.
  for op in [b"\x87\x06", b"\xf7\xf1", b"\x50\x50"] {
    let rejected = ssa_block(7UL, copy + op + tail, [0UL, 23UL])
    assert_true(private_branches32([head, rejected], labels, true).is_empty())
  }
  let lock_head = ssa_block(0UL, b"\x8b\x06\x3b\x46\x04\x73\x11", [24UL, 7UL])
  let locked = ssa_block(
    7UL,
    copy + b"\xf0\xff\x06\x01\x56\x08\x47\x49\x75\xe8",
    [0UL, 24UL],
  )
  assert_true(private_branches32([lock_head, locked], labels, false).is_empty())
}

///|
test "PE32 table reads require one page for all indices and all bytes" {
  fn tables(body : Bytes) -> BranchTrip {
    let len = body.length() + 3
    let code = body + b"\x49\x75" + Bytes::make(1, (256 - len).to_byte())
    let b = ssa_block(0UL, code, [0UL, len.to_uint64()])
    indexed_trip32([b], Map([(0UL, 0)]), 0, true).unwrap()
  }
  // EAX = byte[esi] & 15, EDX = dword[base + EAX*4].
  let select_ = b"\x0f\xb6\x06\x83\xe0\x0f\x8b\x14\x85"
  let put = b"\x01\x17\x46"
  let hit = tables(select_ + b"\xc0\x4f\x03\x00" + put)
  assert_eq(hit.pages.length(), 1)
  for id, base in hit.pages {
    assert_eq(base, 0x34000UL)
    assert_true(hit.step.nodes[id - @ir.SLOTS] is Check(_, 4, false, false))
  }
  for off in [0xc1, 0xc4] {
    let miss = tables(
      select_ + Bytes::make(1, off.to_byte()) + b"\x4f\x03\x00" + put,
    )
    assert_true(miss.pages.is_empty())
  }
  // Read and then update a neighbouring field via a loaded base.
  let span = tables(b"\x8b\x45\x00\x8b\x10\x42\x89\x50\x04")
  let u = span.updates.unwrap()
  let pair = u.probes[span.step.stores[0].address]
  assert_eq(pair.delta, 4)
  assert_true(u.probes[pair.anchor].writes)
}

///|
test "PE32 indexed trips keep physical ranges separate for load-dependent fields" {
  fn plan(bytes : Bytes, observe : Bool) -> BranchTrip? {
    let len = bytes.length() + 3
    let code = bytes + b"\x49\x75" + Bytes::make(1, (256 - len).to_byte())
    let b = ssa_block(0UL, code, [0UL, len.to_uint64()])
    indexed_trip32([b], Map([(0UL, 0)]), 0, observe)
  }

  // Store [EAX], [EAX-4]. Read [EAX], then [ESI]. Reload EAX
  // after both stores, so its new value needs a distinct symbol.
  let load = b"\x8b\x45\x00"
  let stores = b"\x89\x10\x89\x50\xfc"
  let body = load + stores + b"\x03\x10\x03\x16" + load + b"\x03\x10"
  let trip = plan(body, true).unwrap()
  assert_eq(trip.budget, 9)
  assert_true(trip.fixed is Some([(0, 0x200000001UL)]))
  assert_true(plan(body, false).unwrap().fixed is Some([]))
  let u = trip.updates.unwrap()
  assert_eq(u.first, -1)
  let first = trip.step.stores[0]
  let prior = u.probes[trip.step.stores[1].address]
  assert_eq(prior.anchor, first.address)
  assert_eq(prior.delta, -4)
  assert_false(prior.single_page)
  let mut loads = 0
  for node in trip.step.nodes {
    if node is Load(ptr, 0, 4) {
      let read = u.reads[ptr]
      if loads == 0 {
        assert_true(u.fixed[ptr])
        assert_true(u.probes[ptr].single_page)
      } else if loads == 1 {
        assert_eq(read.forwarded, Some(first.value))
        assert_true(read.hazards.is_empty())
      } else {
        assert_true(read.forwarded is None)
        assert_eq(read.hazards.length(), 2)
      }
      loads += 1
    }
  }
  assert_eq(loads, 5)

  // Incoming CF, implicit/explicit locks, x87 and a possible DIV
  // exception cannot be silently lifted into a pure integer path.
  for
    op in [b"\x11\xc2", b"\x87\x06", b"\xf0\xff\x06", b"\xd9\x06", b"\xf7\xf1"] {
    assert_true(plan(op + body, true) is None)
  }
  assert_true(plan(load + stores + stores + stores + stores, true) is Some(_))
  assert_true(
    plan(load + stores + stores + stores + stores + b"\x89\x10", true) is None,
  )
}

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
