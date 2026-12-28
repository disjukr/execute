// SPDX-License-Identifier: MIT

///|
fn ssa_block(
  pc : UInt64,
  bytes : Bytes,
  successors : Array[UInt64],
  long_mode~ : Bool = false,
) -> @cfg.Block {
  let image = @ir.Image::new(bytes, pc, long_mode~)
  let steps = []
  let mut at = pc
  while image.contains(at) {
    let step = image.step(at) catch { _ => abort("bad test code") }
    steps.push(step)
    at = step.next
  }
  flat_block({ pc, steps, root: pc == 0UL, successors, }, true).0
}

///|
test "region SSA shares one updated index between a checked comparison and an array address" {
  for mode in [false, true] {
    let blocks = [
      // add edi,1 ; jmp compare
      ssa_block(0UL, b"\x83\xc7\x01\xeb\x0b", [16UL], long_mode=mode),
      // cmp edi,[esp+36] ; jb address
      ssa_block(16UL, b"\x3b\x7c\x24\x24\x72\x0a", [32UL, 22UL], long_mode=mode),
      // mov esi,edi ; shl esi,5 ; add esi,[ebx+36] ; mov eax,[esi+28] ; jmp header
      ssa_block(
        32UL,
        b"\x89\xfe\xc1\xe6\x05\x03\x73\x24\x8b\x46\x1c\xeb\xd3",
        [0UL],
        long_mode=mode,
      ),
    ]
    let parts = blocks.map(b => optimize(b.steps, split_stores=true))
    guard region_graph(blocks, parts, []) is Some(g) else {
      fail("invalid SSA")
    }
    let index = g.code[0][0].value(7)
    let updated = g.out[0][7]
    assert_true(index != updated)
    assert_eq(g.phis[index].args, [7, updated])
    assert_eq(g.code[1][0].value(7), updated)
    assert_eq(g.code[2][0].value(7), updated)
    let plan = optimize_region(blocks, parts, [], [[], [], []]).unwrap()
    assert_false(plan.input_flags)
    assert_true(plan.branches[1] is Some({ slot: @ir.CF, .. }))
    let guarded = optimize_region(blocks, parts, [], [[@ir.ZF], [], []]).unwrap()
    assert_true(guarded.input_flags)
    guard plan.flags[0][0] is Some(add) else { fail("missing ADD recipe") }
    assert_true(add.live.any(w => w.0 == 7))
    assert_true(add.recover.writes.all(w => arithmetic_flag(w.0)))
    guard plan.flags[1][0] is Some(cmp) else { fail("missing CMP recipe") }
    assert_true(cmp.live.any(w => w.0 == @ir.CF))
    assert_false(
      cmp.recover.nodes.any(n => n is (Load(_, _, _) | Check(_, _, _, _))),
    )
    let before = g.code[1][0].before
    assert_eq(before.retired, 0)
    assert_eq(before.slots[@ir.PF], g.out[0][@ir.PF])
    // A missing backedge argument is detected before lowering.
    g.phis[index].args[1] = index
    assert_false(g.valid(blocks, parts))
  }
}

///|
test "a join propagates normal and guard uses to both incoming versions" {
  let blocks = [
    ssa_block(0UL, b"\x75\x0e", [16UL, 2UL]),
    ssa_block(2UL, b"\x39\xd8\xeb\x1a", [32UL]),
    ssa_block(16UL, b"\x39\xcf\xeb\x0c", [32UL]),
    ssa_block(32UL, b"\x0f\x92\xc0", []), // setb al
  ]
  let parts = blocks.map(b => optimize(b.steps))
  let graph = region_graph(blocks, parts, []).unwrap()
  let plan = optimize_region(blocks, parts, [], [[], [], [], []]).unwrap()
  assert_true(plan.input_flags)
  let used = graph.normal_uses(blocks, [[], [], [], [@ir.SF]], [
    None,
    None,
    None,
    None,
  ])
  for k in [1, 2] {
    assert_true(used[graph.out[k][@ir.CF]])
    assert_true(used[graph.out[k][@ir.SF]])
    assert_false(used[graph.out[k][@ir.PF]])
  }
}

///|
test "a partial writer keeps the previous recipe observable" {
  let blocks = [
    ssa_block(0UL, b"\x39\xd8\xeb\x0c", [16UL]),
    ssa_block(16UL, b"\xf9", []), // stc, preserving PF through OF
  ]
  let parts = blocks.map(b => optimize(b.steps))
  let plan = optimize_region(blocks, parts, [], [[], []]).unwrap()
  assert_true(plan.flags[0][0] is None)
}

///|
test "an inlined call and checked return share the stack and ordered memory token" {
  let blocks = [
    ssa_block(0UL, b"\xe8\x0b\x00\x00\x00", [16UL]),
    ssa_block(16UL, b"\xc3", []),
    ssa_block(5UL, b"\x8b\x04\x24", []),
  ]
  let parts = blocks.map(b => optimize(b.steps))
  let g = region_graph(blocks, parts, [
    { transfer: Direct, expected: 16UL, retired: 1, },
    { transfer: Return, expected: 5UL, retired: 2, },
  ]).unwrap()
  let call = g.code[0][0]
  let ret = g.code[1][0]
  assert_true(call.effects.last() is Some(Store(0)))
  assert_eq(ret.value(@ir.SP), call.after.slots[@ir.SP])
  assert_eq(ret.effect_input(0), call.after.slots[@ir.SLOTS])
  assert_true(ret.after.slots[@ir.SLOTS] != ret.effect_input(0))
  assert_eq(g.code[2][0].effect_input(0), ret.after.slots[@ir.SLOTS])
  assert_eq(g.code[2][0].value(@ir.PC), ret.after.slots[@ir.PC])
  ret.effects[0] = Store(0)
  assert_false(g.valid(blocks, parts))
}

///|
test "region memory phis discard an alias on either arm and preserve disjoint stack words" {
  for middle in [Some(20), Some(17), None] {
    let blocks = [
      // Store the index, then conditionally bypass a second store.
      ssa_block(0UL, b"\x89\x7c\x24\x10\x75\x1a", [32UL, 6UL]),
      ssa_block(6UL, b"\x88\x03\xeb\x16", [32UL]),
      ssa_block(32UL, b"\x8b\x44\x24\x10", []),
    ]
    let parts = blocks.map(b => optimize(b.steps, split_stores=true))
    let graph = region_graph(blocks, parts, []).unwrap()
    let result = graph.stack_words(blocks, parts, (step, _, _) => {
      if step.pc == 6UL {
        middle
      } else {
        Some(16)
      }
    })
    if middle == Some(20) {
      let plan = result.unwrap()
      assert_true(plan.save[0].is_empty())
      assert_true(
        plan.read[2][0] is Some({ offset: 16, value: WordRegister(7), .. }),
      )
    } else {
      assert_true(result is None)
    }
  }
}
