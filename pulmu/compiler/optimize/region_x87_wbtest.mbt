// SPDX-License-Identifier: MIT

///|
test "fixed x87 cells meet at a diamond and the loop header" {
  for mode in [false, true] {
    fn project(
      right : Bytes,
      pop : Bytes,
      root : Bool,
      reject : Bool,
      pending : Bool,
    ) -> Array[Map[Int32, FloatSite]]? {
      let header = ssa_block(
        0UL,
        b"\xd9\x03\x75\x0c",
        [4UL, 16UL],
        long_mode=mode,
      )
      let arm = ssa_block(16UL, right, [32UL], long_mode=mode)
      let blocks = [
        header,
        ssa_block(4UL, b"\xeb\x1a", [32UL], long_mode=mode),
        { ..arm, root, },
        ssa_block(32UL, pop, [0UL], long_mode=mode),
      ]
      let parts = blocks.map(b => optimize(b.steps, split_stores=true))
      let g = region_graph(blocks, parts, []).unwrap()
      let hints = if reject {
        Some(Map([(0UL, @ir.X87_REJECTED)]))
      } else {
        None
      }
      g.float_frame(blocks, parts, hints, defer_tags=pending)
    }
    let link = b"\xeb\x0e"
    let pop = b"\xd9\x1b\xeb\xdc"
    let ok = project(link, pop, false, false, false).unwrap()
    assert_true(project(link, pop, false, false, true) is Some(_))
    // A bare FNSTSW AX at nonzero depth must see the intervening push.
    let status = b"\xdf\xe0\xeb\x0c"
    assert_true(project(status, pop, false, false, false) is Some(_))
    assert_true(project(status, pop, false, false, true) is Some(_))
    assert_eq(ok[0][0].height, 0)
    assert_eq(ok[3][0].height, 1)
    assert_eq(ok[3][0].plan.stages[0].height, -1)
    // Start midway, disagree on one arm, leak a cell per trip,
    // reject an observed expression, or read the raw 80-bit image.
    assert_true(project(link, pop, true, false, false) is None)
    assert_true(project(b"\xd9\x03\xeb\x0c", pop, false, false, false) is None)
    assert_true(project(link, b"\xeb\xde", false, false, false) is None)
    assert_true(project(link, pop, false, true, false) is None)
    assert_true(project(link, b"\xdb\x3b\xeb\xdc", false, false, false) is None)
  }
}

///|
test "dense PE32 groups keep six precise store exits without widening region plans" {
  // Each result depends on the previous store. Commit at every FSTP.
  let field = b"\xd9\x03\xd8\x4b\x04\xd8\x43\x08\xd9\x1b"
  let pair = field + field
  let code = pair + pair + pair + field
  let block = ssa_block(0UL, code, [], long_mode=false)
  let body = baseline(block.steps)
  let (small, _) = single_x87(block.steps, body, 0, grouping=FixedCells).unwrap()
  assert_eq(small, 12)
  let group = baseline_frame32([block], _ => body, None).unwrap().sites[0]
  assert_eq(group.length(), 2)
  assert_eq(group[0].until, 24)
  assert_eq(group[24].until, 28)
  let plan = group[0].plan
  assert_eq(plan.stages.length(), 6)
  for i, stage in plan.stages {
    assert_eq(stage.count, (i + 1) * 4)
    assert_eq(stage.height, 0)
    assert_true(stage.exit is Write(_, _, _))
  }
  let denied = Map([(block.steps[20].pc, @ir.X87_REJECTED)])
  let (cut, _) = single_x87(
    block.steps,
    body,
    0,
    grouping=Dense32,
    x87=Some(denied),
  ).unwrap()
  assert_eq(cut, 20)
}

///|
test "only owned PE32 temporaries can defer tags by stack height" {
  fn accepts(bytes : Bytes, cycles : Bool) -> Bool {
    let b = ssa_block(
      0UL,
      bytes,
      [0UL, bytes.length().to_uint64()],
      long_mode=false,
    )
    let parts = baseline(b.steps)
    baseline_frame32([b], _ => parts, None, cycles~)
    is Some({ caller: false, .. })
  }
  let balanced = b"\xd9\x03\x40\xd9\x1f\x49\x75\xf8"
  assert_true(accepts(balanced, true))
  assert_false(accepts(balanced, false))
  // Reading through a caller slot is safe. Updating it through
  // FST, a reverse arithmetic destination or FXCH is not.
  assert_true(accepts(b"\xd9\x03\x40\xd8\xc1\xd9\x1f\x49\x75\xf6", true))
  assert_false(accepts(b"\xd9\x03\xdd\xd1\xd9\x1f\x49\x75\xf7", true))
  assert_false(accepts(b"\xd9\x03\xdc\xc1\xd9\x1f\x49\x75\xf7", true))
  assert_false(accepts(b"\xd9\x03\xd9\xc9\xd9\x1f\x49\x75\xf7", true))
  // A value leaked to the next trip, a pop from the caller, and
  // an intervening save of the physical register bank.
  assert_false(accepts(b"\xd9\x03\x49\x75\xfb", true))
  assert_false(accepts(b"\xd9\x1f\xd9\x03\x49\x75\xf9", true))
  assert_false(accepts(b"\xd9\x03\x0f\xae\x03\xd9\x1f\x49\x75\xf6", true))
}

///|
test "a balanced PE32 self edge may update a live caller slot" {
  fn frame(bytes : Bytes, wide : Bool) -> BaselineCells? {
    let b = ssa_block(
      0UL,
      bytes,
      [0UL, bytes.length().to_uint64()],
      long_mode=false,
    )
    let parts = baseline(b.steps)
    let hints = if wide { Some(Map([(0UL, @ir.X87_WIDE)])) } else { None }
    baseline_frame32([b], _ => parts, hints, cycles=true)
  }

  // A normal FLD, FADDP reduction writes the original ST(0).
  let sum = b"\xd9\x03\xde\xc1\x49\x75\xf9"
  assert_true(frame(sum, false) is Some({ caller: true, wide: false, .. }))
  assert_true(frame(sum, true) is Some({ caller: true, wide: true, .. }))
  // A separate FST m32 consumes an exact binary32. Its pending
  // interpretation must agree with every other group in this module.
  let mixed = b"\xd9\x03\xde\xc1\x40\xd9\x17\x49\x75\xf6"
  assert_true(frame(mixed, true) is Some({ caller: true, wide: false, .. }))
  // Pop and replace a caller, or write a potentially empty slot.
  assert_true(
    frame(b"\xd9\x1f\xd9\x03\x49\x75\xf9", false) is Some({ caller: true, .. }),
  )
  assert_true(
    frame(b"\xd9\x03\xdd\xd1\xd9\x1f\x49\x75\xf7", false)
    is Some({ caller: true, .. }),
  )
  assert_true(frame(b"\xd9\x03\x49\x75\xfb", false) is None)
  assert_true(frame(b"\xd9\x03\x0f\xae\x03\xd9\x1f\x49\x75\xf6", false) is None)
  let suffix = ssa_block(0UL, b"\xd9\x03\xde\xc1", [], long_mode=false)
  assert_true(
    baseline_frame32([suffix], _ => baseline(suffix.steps), None, cycles=true)
    is None,
  )
}

///|
test "x87 tag recovery requires invariant occupancy at every checkpoint" {
  fn backedge(bytes : Bytes) -> @cfg.Block {
    ssa_block(0UL, bytes, [0UL, bytes.length().to_uint64()], long_mode=false)
  }

  fn frame(bytes : Bytes) -> BaselineCells {
    let b = backedge(bytes)
    baseline_frame32([b], _ => baseline(b.steps), None, cycles=true).unwrap()
  }

  let sum = b"\xd9\x03\xde\xc1\x49\x75\xf9"
  assert_true(frame(sum) is { accumulators: 1, single_guard: true, .. })
  // Two independent expressions may share the tag proof, but one
  // completed group is insufficient to skip the other group's guard.
  let pair = b"\xd9\x03\xde\xc1\x40\xd9\x03\xde\xc2\x49\x75\xf4"
  assert_true(frame(pair) is { accumulators: 5, single_guard: false, .. })
  // Storing the pushed value before FADDP exposes a different TOP
  // at the intermediate checkpoint, even though the block balances.
  let partial = b"\xd9\x03\xd9\x17\xde\xc1\x49\x75\xf7"
  assert_true(frame(partial) is { accumulators: 0, single_guard: false, .. })
  // FST ST(1) accepts an empty destination. Neither the live tag nor
  // the occupancy check for a subsequent iteration can be deferred.
  let hole = b"\xd9\x03\xdd\xd1\xd9\x1f\x49\x75\xf7"
  assert_eq(frame(hole).accumulators, 0)
  // One public loop updates ST(7). The other uses it as a temporary.
  // A pending bit alone does not distinguish their two writes.
  let first = backedge(b"\xd8\xc7\xdc\xc7\x49\x75\xf9")
  let second = ssa_block(32UL, sum, [32UL, 39UL], long_mode=false)
  let both = [first, second]
  let mixed = baseline_frame32(
    both,
    i => baseline(both[i].steps),
    None,
    cycles=true,
  ).unwrap()
  assert_eq(mixed.accumulators, 0)
}

///|
test "deferred tag writes require an owned stack at every store" {
  for mode in [false, true] {
    fn accepts(bytes : Bytes, depth : Int32) -> Bool {
      let block = ssa_block(0UL, bytes, [], long_mode=mode)
      let parts = optimize(block.steps, split_stores=true)
      let (end, plan) = single_x87(block.steps, parts, 0, grouping=FixedCells).unwrap()
      end == parts.length() && plan.owns_top(depth)
    }
    // The pending image can survive a pop, including a zero.
    assert_true(accepts(b"\xd9\xee\xd9\x13\xd9\x1b", 0))
    assert_true(accepts(b"\xd9\xe8\xd9\xe0", 6))
    assert_false(accepts(b"\xd9\xe8\xd9\xe0", 7))
    assert_true(accepts(b"\xd8\xc0\xd9\x1b", 1))
    assert_false(accepts(b"\xd8\xc0\xd9\x1b", 0))
    // An unchecked ST(2) destination is outside a one-cell stack.
    assert_false(accepts(b"\xd9\xe8\xdd\xd2", 0))
    assert_true(accepts(b"\xd9\xe8\xdd\xd2", 2))
    // At the store before the final pop depth eight is observable.
    assert_false(accepts(b"\xd9\xe8\xd9\x13\xd9\x1b", 7))
  }
}
