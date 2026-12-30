// SPDX-License-Identifier: MIT

///|
test "checked GVN can reuse a sum after a read without reordering memory" {
  for wide in [false, true] {
    let first = ssa_block(0UL, b"\x8d\x04\x11\xeb\x0b", [16UL], long_mode=wide)
    let read = ssa_block(16UL, b"\x8b\x0f\x8d\x34\x13", [], long_mode=wide)
    fn plan(end : @cfg.Block) -> RegionSchedule? raise {
      let blocks = [first, end]
      let parts = blocks.map(b => optimize(b.steps, split_stores=true))
      let graph = region_graph(blocks, parts, []).unwrap()
      if graph.inline_schedule(blocks, parts) is Some((result, new_graph)) {
        assert_true(new_graph.valid(blocks, result.parts))
        Some(result)
      } else {
        None
      }
    }
    let consumer = ssa_block(16UL, b"\x8b\x1f\x8d\x34\x0a", [], long_mode=wide)
    let result = plan(consumer).unwrap()
    let step = result.parts[1][0].step
    assert_true(result.reused > 0 && result.eliminated > 0)
    assert_true(step.writes.contains((6, 0)))
    assert_eq(step.nodes.filter(n => n is Check(_, _, _, _)).length(), 1)
    assert_eq(step.nodes.filter(n => n is Load(_, _, _)).length(), 1)
    assert_true(plan(read) is None)
    assert_true(plan({ ..consumer, root: true, }) is None)
  }
}

///|
test "checked GVN preserves a store between identical addresses" {
  for wide in [false, true] {
    let blocks = [
      ssa_block(0UL, b"\x8d\x04\x11\xeb\x0b", [16UL], long_mode=wide),
      ssa_block(
        16UL,
        b"\x8b\x1f\x8d\x34\x0a\xc6\x07\x00\x8b\x0f",
        [],
        long_mode=wide,
      ),
    ]
    let parts = blocks.map(b => optimize(b.steps, split_stores=true))
    let (plan, rebuilt) = region_graph(blocks, parts, [])
      .unwrap()
      .inline_schedule(blocks, parts)
      .unwrap()
    assert_true(rebuilt.valid(blocks, plan.parts))
    assert_eq(plan.parts[1].length(), 3)
    for i in [0, 2] {
      let step = plan.parts[1][i].step
      assert_true(step.nodes.any(n => n is Load(_, _, 4)))
    }
    assert_eq(plan.parts[1][1].step.stores.length(), 1)
  }
}

///|
test "a copied return value keeps its incoming flags only on proved incoming edges" {
  for wide in [false, true] {
    let calc = ssa_block(0UL, b"\x21\xc8\xeb\x0c", [16UL], long_mode=wide)
    let end = ssa_block(32UL, b"\x85\xc0\x74\x02", [], long_mode=wide)
    fn run(code : Bytes, root : Bool) -> @ir.Step {
      let pass = ssa_block(16UL, code, [32UL], long_mode=wide)
      let blocks = [calc, pass, { ..end, root, }]
      let parts = blocks.map(b => optimize(b.steps, split_stores=true))
      let graph = region_graph(blocks, parts, []).unwrap()
      match graph.inline_schedule(blocks, parts) {
        Some((plan, _)) => plan.parts[2][0].step
        None => parts[2][0].step
      }
    }
    let jump = b"\xeb\x0e"
    let reused = run(jump, false)
    assert_false(reused.writes.any(w => arithmetic_flag(w.0)))
    assert_true(reused.nodes.any(n => n is Select(@ir.ZF, _, _)))
    let changed = run(b"\xf9\xeb\x0d", false)
    assert_true(changed.writes.any(w => w.0 == @ir.CF))
    assert_false(changed.writes.any(w => w.0 == @ir.ZF))
    let other = run(jump, true)
    assert_true(other.writes.any(w => w.0 == @ir.ZF))
    let narrow = run(b"\x88\xd0\xeb\x0c", false)
    assert_true(narrow.writes.any(w => w.0 == @ir.ZF))
  }
}

///|
test "a repeated test must lose the first trip flag when the backedge becomes live" {
  for mode in [false, true] {
    // After the first branch, EAX is no longer the original zero.
    let blocks = [
      ssa_block(0UL, b"\xb8\x00\x00\x00\x00\xeb\x09", [16UL], long_mode=mode),
      ssa_block(16UL, b"\x83\xe0\x01\xeb\x0b", [32UL], long_mode=mode),
      ssa_block(32UL, b"\x85\xc0\xeb\x0c", [48UL], long_mode=mode),
      ssa_block(48UL, b"\x74\x0e", [64UL, 50UL], long_mode=mode),
      ssa_block(50UL, b"\x90", [], long_mode=mode),
      ssa_block(64UL, b"\x8d\x40\x01\xeb\xcb", [16UL], long_mode=mode),
    ]
    let parts = blocks.map(b => optimize(b.steps, split_stores=true))
    let graph = region_graph(blocks, parts, []).unwrap()
    let (plan, rebuilt) = graph.inline_schedule(blocks, parts).unwrap()
    assert_true(rebuilt.valid(blocks, plan.parts))
    assert_true(plan.reused > 0)
    assert_eq(plan.targets[3], None)
    assert_true(plan.reachable[4] && plan.reachable[5])
  }
}
