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
fn field_plan(blocks : Array[@cfg.Block]) -> Map[UInt64, RegionAccess]? {
  let parts = blocks.map(b => optimize(b.steps, split_stores=true))
  let guards = blocks.map(_ => [])
  let sites = Map([])
  for block in blocks {
    for step in block.steps {
      sites[step.pc] = true
    }
  }
  let plan = optimize_region(blocks, parts, [], guards, field_sites=Some(sites)).unwrap()
  plan.fields
}

///|
test "region address numbers share index and displacement through an unchanged branch" {
  for mode in [false, true] {
    let field = b"\xd9\x44\xbe\x04"
    let entry = ssa_block(
      0UL,
      b"\xd9\x44\xbe\x04\x75\x0a",
      [6UL, 16UL],
      long_mode=mode,
    )
    let left = ssa_block(6UL, b"\xeb\x18", [32UL], long_mode=mode)
    let tail = ssa_block(32UL, field, [], long_mode=mode)
    fn plan(right : Bytes, last : @cfg.Block) -> Map[UInt64, RegionAccess]? {
      field_plan([
        entry,
        left,
        ssa_block(16UL, right, [32UL], long_mode=mode),
        last,
      ])
    }
    let result = plan(b"\x31\xc0\xeb\x0c", tail).unwrap()
    assert_true(result[0UL].capture)
    assert_false(result[32UL].capture)
    assert_eq(result[0UL].slot, result[32UL].slot)
    // One arm updates the base or the scaled index.
    assert_true(plan(b"\xff\xc6\xeb\x0c", tail) is None)
    assert_true(plan(b"\xff\xc7\xeb\x0c", tail) is None)
    for other in [b"\xd9\x44\xbe\x05", b"\xd9\x44\x7e\x04"] {
      assert_true(
        plan(b"\xeb\x0e", ssa_block(32UL, other, [], long_mode=mode)) is None,
      )
    }
  }
}

///|
test "the same register does not prove equal addresses across a truncation or a segment change" {
  let head = ssa_block(0UL, b"\xd9\x46\x04\xeb\x0b", [16UL], long_mode=true)
  let full = ssa_block(16UL, b"\xd9\x46\x04", [], long_mode=true)
  assert_true(field_plan([head, full]) is Some(_))
  for other in [b"\x67\xd9\x46\x04", b"\x64\xd9\x46\x04"] {
    assert_true(
      field_plan([head, ssa_block(16UL, other, [], long_mode=true)]) is None,
    )
  }
}

///|
test "numbering cannot reuse an address produced on just one incoming edge" {
  let blocks = [
    ssa_block(0UL, b"\x75\x0e", [2UL, 16UL]),
    ssa_block(2UL, b"\xd9\x46\x04\xeb\x19", [32UL]),
    ssa_block(16UL, b"\xeb\x0e", [32UL]),
    ssa_block(32UL, b"\xd9\x46\x04", []),
  ]
  assert_true(field_plan(blocks) is None)
}

///|
test "memory forwarding keeps disjoint stores but rejects partial and page aliases" {
  for mode in [false, true] {
    let first = ssa_block(0UL, b"\xd9\x46\x04\xeb\x0b", [16UL], long_mode=mode)
    let last = ssa_block(32UL, b"\xd9\x46\x04", [], long_mode=mode)
    fn proof(bytes : Bytes) -> ReadProof {
      let writes = ssa_block(16UL, bytes, [32UL], long_mode=mode)
      let reads = field_plan([first, writes, last]).unwrap()
      reads[32UL].proof
    }
    // Offsets 0..3 and 8..11 are adjacent. A different guest page
    // can refer to exactly the same four bytes in physical memory.
    assert_true(proof(b"\x89\x16\xeb\x0c") is Unchanged)
    assert_true(proof(b"\x89\x56\x08\xeb\x0b") is Unchanged)
    assert_true(proof(b"\x89\x56\x01\xeb\x0b") is Recheck)
    assert_true(proof(b"\x89\x56\x04\xeb\x0b") is Recheck)
    assert_true(proof(b"\x89\x56\x07\xeb\x0b") is Recheck)
    assert_true(proof(b"\x89\x96\x04\x10\x00\x00\xeb\x08") is Recheck)
    assert_true(proof(b"\x89\x57\x04\xeb\x0b") is Recheck)
  }
}

///|
test "a write on just one incoming edge can kill the value without killing its address" {
  let first = ssa_block(0UL, b"\xd9\x46\x04\x75\x0b", [5UL, 16UL])
  let left = ssa_block(5UL, b"\xeb\x19", [32UL])
  let last = ssa_block(32UL, b"\xd9\x46\x04", [])
  for
    (byte, reuse) in [
      (b"\x89\x56\x08\xeb\x0b", true),
      (b"\x89\x56\x06\xeb\x0b", false),
    ] {
    let right = ssa_block(16UL, byte, [32UL])
    let uses = field_plan([first, left, right, last]).unwrap()
    assert_eq(uses[0UL].slot, uses[32UL].slot)
    assert_eq(uses[32UL].proof is Unchanged, reuse)
  }
  let span = ReadProof::StackRange(9, 13)
  assert_true(span.join(Unchanged) is StackRange(9, 13))
  assert_true(span.join(StackRange(2, 6)) is StackRange(2, 13))
  assert_true(span.join(Recheck) is Recheck)
}

///|
test "region induction combines phase, scale, displacement and address width" {
  fn detect(
    wide : Bool,
    after : Bool,
    body : Bytes,
    change : Bytes,
  ) -> RegionRange? {
    let first = if after { change } else { body }
    let second = if after { body } else { change }
    let blocks = [
      ssa_block(0UL, first, [16UL], long_mode=wide),
      ssa_block(16UL, second, [0UL], long_mode=wide),
    ]
    let parts = blocks.map(b => optimize(b.steps, split_stores=true))
    let edges : Array[@ir.LoopEdge] = [
      { transfer: Direct, expected: 16UL, retired: 1, },
      { transfer: Direct, expected: 0UL, retired: 2, },
    ]
    let graph = region_graph(blocks, parts, edges).unwrap()
    graph.counted_range(blocks, edges)
  }
  let read = b"\x8b\x44\xbb\x0c"
  for wide in [false, true] {
    let up = if wide { b"\x48\x83\xc7\x01" } else { b"\x83\xc7\x01" }
    let down = if wide { b"\x48\x83\xef\x01" } else { b"\x83\xef\x01" }
    for after in [false, true] {
      let forward = detect(wide, after, read, up).unwrap()
      assert_eq(forward.stride, 4)
      assert_eq(forward.offset, if after { 16UL } else { 12UL })
      assert_eq(forward.terms.length(), 2)
      let reverse = detect(wide, after, read, down).unwrap()
      assert_eq(reverse.stride, -4)
      assert_eq(reverse.offset, if after { 8UL } else { 12UL })
      assert_true(detect(wide, after, read, b"\x01\xcf") is None)
      assert_true(detect(wide, after, b"\x89\x44\xbb\x0c", up) is None)
    }
  }
  // The next EDI update wraps at 32 bits but this read uses RDI.
  assert_true(detect(true, false, read, b"\x83\xc7\x01") is None)
  assert_true(
    detect(true, true, b"\x67\x8b\x44\xbb\x0c", b"\x83\xc7\x01") is Some(_),
  )
}

///|
fn schedule_test(blocks : Array[@cfg.Block]) -> RegionSchedule? {
  let parts = blocks.map(b => optimize(b.steps, split_stores=true))
  let guards = blocks.map(_ => [])
  optimize_region(blocks, parts, [], guards, fold_region=true).unwrap().schedule
}

///|
test "GVN reuses a live scalar definition across a jump on both ISAs" {
  for mode in [false, true] {
    // LEA EAX,[ECX+EDX]. Reverse base and index in the consumer.
    let head = ssa_block(0UL, b"\x8d\x04\x11\xeb\x0b", [16UL], long_mode=mode)
    let tail = ssa_block(32UL, b"\x8d\x34\x0a", [], long_mode=mode)
    fn run(code : Bytes) -> RegionSchedule? {
      let middle = ssa_block(16UL, code, [32UL], long_mode=mode)
      schedule_test([head, middle, tail])
    }
    let plan = run(b"\xeb\x0e").unwrap()
    assert_true(plan.reused > 0 && plan.eliminated > 0)
    assert_true(plan.parts[2][0].step.writes.contains((6, 0)))
    // A change to an input or to the register holding the result
    // invalidates the copy. The unmodified input PC still retires.
    for clobber in [b"\xff\xc1\xeb\x0c", b"\xff\xc0\xeb\x0c"] {
      if run(clobber) is Some(other) {
        assert_eq(other.reused, 0)
      }
    }
  }
}

///|
test "SCCP follows executable phi inputs through a block that never reads the constant" {
  for mode in [false, true] {
    let blocks = [
      ssa_block(0UL, b"\xb8\x01\x00\x00\x00\xeb\x09", [16UL], long_mode=mode),
      ssa_block(16UL, b"\xeb\x0e", [32UL], long_mode=mode),
      ssa_block(32UL, b"\x83\xf8\x01\x74\x0b", [48UL, 37UL], long_mode=mode),
      ssa_block(37UL, b"\xb8\x02\x00\x00\x00\xeb\x14", [64UL], long_mode=mode),
      ssa_block(48UL, b"\xeb\x0e", [64UL], long_mode=mode),
      ssa_block(64UL, b"\x83\xf8\x01\x74\x0b", [80UL, 69UL], long_mode=mode),
    ]
    let plan = schedule_test(blocks).unwrap()
    assert_eq(plan.branches, 2)
    assert_eq(plan.targets[2], Some(48UL))
    assert_eq(plan.targets[5], Some(80UL))
    assert_false(plan.reachable[3])
    let verified = plan.verify(blocks, []).unwrap()
    assert_eq(verified.pred[5], [4])
    assert_true(verified.valid(blocks, plan.parts))
    // An independent public entry reopens both arms at the join.
    blocks[3] = { ..blocks[3], root: true, }
    assert_eq(schedule_test(blocks).unwrap().targets[5], None)
  }
}

///|
test "a backedge that changes the first-trip constant keeps the loop condition live" {
  for mode in [false, true] {
    let blocks = [
      ssa_block(0UL, b"\xb8\x01\x00\x00\x00\xeb\x09", [16UL], long_mode=mode),
      ssa_block(16UL, b"\x83\xf8\x01\x74\x0b", [32UL, 21UL], long_mode=mode),
      ssa_block(32UL, b"\x83\xc0\x01\xeb\xeb", [16UL], long_mode=mode),
    ]
    if schedule_test(blocks) is Some(plan) {
      assert_eq(plan.targets[1], None)
      assert_eq(plan.branches, 0)
    }
  }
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
    let edges : Array[@ir.LoopEdge] = [
      { transfer: Direct, expected: 16UL, retired: 2, },
      { transfer: Conditional, expected: 32UL, retired: 4, },
      { transfer: Direct, expected: 0UL, retired: 9, },
    ]
    // A reloaded base defeats the proof even when the index is affine.
    assert_true(g.counted_range(blocks, edges) is None)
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
test "only differing reaching definitions need block parameters" {
  for mode in [false, true] {
    let blocks = [
      // The load and TEST dominate the split, the join and its backedge.
      ssa_block(0UL, b"\x8b\x03\x85\xf6\x74\x0a", [16UL, 6UL], long_mode=mode),
      ssa_block(6UL, b"\x89\xc1\xeb\x16", [32UL], long_mode=mode),
      ssa_block(16UL, b"\x89\xd1\xeb\x0c", [32UL], long_mode=mode),
      ssa_block(32UL, b"\xff\xc9\x75\xfc", [32UL, 36UL], long_mode=mode),
    ]
    let parts = blocks.map(b => optimize(b.steps))
    let g = region_graph(blocks, parts, []).unwrap()
    let header = g.code[3][0].before.slots
    for slot in [0, @ir.CF, @ir.SLOTS] {
      assert_eq(header[slot], g.out[0][slot])
      assert_false(g.phis.contains(header[slot]))
    }
    for slot in [1, @ir.ZF, @ir.PC] {
      let phi = g.phis[header[slot]]
      assert_eq(phi.block, 3)
      assert_eq(phi.args, [g.out[1][slot], g.out[2][slot], g.out[3][slot]])
    }
    // A separately callable arm sees the original frame and memory.
    // Its merged value must then propagate to the next join too.
    blocks[1] = { ..blocks[1], root: true, }
    let fork = region_graph(blocks, parts, []).unwrap()
    for slot in [0, @ir.SLOTS] {
      let branch = fork.code[1][0].before.slots[slot]
      assert_true(fork.phis[branch].args.contains(slot))
      let merged = fork.code[3][0].before.slots[slot]
      assert_true(fork.phis[merged].args.contains(branch))
      assert_true(fork.phis[merged].args.contains(fork.out[0][slot]))
    }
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
test "private flags cross a join only on paths ending in a full replacement" {
  for wide in [false, true] {
    let arms = [
      ssa_block(0UL, b"\x75\x0e", [16UL, 2UL], long_mode=wide),
      ssa_block(2UL, b"\x39\xd8\xeb\x1a", [32UL], long_mode=wide),
      ssa_block(16UL, b"\x39\xcf\xeb\x0c", [32UL], long_mode=wide),
    ]
    fn join(tail : Bytes, guards : Array[Int32]) {
      let blocks = arms + [ssa_block(32UL, tail, [], long_mode=wide)]
      body_flags(blocks, blocks.map(b => optimize(b.steps)), [
        [],
        [],
        [],
        guards,
      ])
    }
    // Both incoming CFs supply ADC and each incoming PF can be
    // required by a guard. A later RET still exposes ADC's result.
    let plans = join(b"\x11\xd8\xc3", [@ir.PF]).unwrap()
    for arm in [1, 2] {
      let split = plans[(arm, 0)]
      assert_true(split.live.any(p => p.0 == @ir.CF))
      assert_true(split.live.any(p => p.0 == @ir.PF))
      assert_true(split.recover.writes.any(p => p.0 == @ir.AF))
    }
    assert_eq(plans.length(), 2)
    assert_true(join(b"\xc3", []) is None)
    assert_true(join(b"\xf9\xc3", []) is None)
    assert_true(join(b"\xff\xc0\xc3", []) is None)
    assert_true(join(b"\xd3\xe0\xc3", []) is None)
    assert_true(join(b"\xff\xe0", []) is None)
  }
}

///|
test "an open branch carries all flags to the unknown destination" {
  let blocks = [
    ssa_block(0UL, b"\x39\xd8\x75\x0c", [16UL, 4UL]),
    ssa_block(4UL, b"\x31\xc0\xc3", []),
  ]
  assert_true(
    body_flags(blocks, blocks.map(b => optimize(b.steps)), [[], []]) is None,
  )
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
