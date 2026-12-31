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
  let (flags, live) = leaf_recovery(two).unwrap()
  assert_eq(flags.writes.length(), 6)
  assert_true(live.length() < two.outputs.length())
  assert_true(flags.nodes.all(n => n is Parameter(_) || pure_integer(n)))
  // No flag recovery if a short return still needs incoming carry,
  // if a guard reads it, or if an arm did not write all six flags.
  let partial = two.outputs.map(o => {
    if o.target is Register(@ir.CF) {
      { ..o, values: [o.values[0], @ir.CF], }
    } else {
      o
    }
  })
  assert_true(leaf_recovery({ ..two, outputs: partial, }) is None)
  let incoming : LeafFlow = Guarded([(@ir.CF, true)], two.flow)
  assert_true(leaf_recovery({ ..two, flow: incoming, }) is None)
  let absent = two.outputs.filter(o => !(o.target is Register(@ir.PF)))
  assert_true(leaf_recovery({ ..two, outputs: absent, }) is None)
  // CMP ECX,[EBX] can fault or observe another value on replay.
  // The recipe must refer to an operand captured at commit.
  let indirect = joined.copy()
  indirect[4] = ssa_block(0x105UL, b"\x83\xc6\x04\x41\x3b\x0b\x72\xf3", [
    0x100UL, 0x10dUL,
  ])
  let memory = float_cycle(indirect, edges, limit=2).unwrap()
  let (late, captured) = leaf_recovery(memory).unwrap()
  assert_true(late.nodes.all(n => n is Parameter(_) || pure_integer(n)))
  assert_true(
    captured.any(out => {
      out.target is Register(slot) &&
      arithmetic_flag(slot) &&
      out.values.any(id => memory.reads.contains(id))
    }),
  )
  // Re-root a balanced nested call at the caller's entry. A
  // conditional backedge after both RETs completes the same work.
  let rotated = [
    { ..back, root: true, },
    { ..first, root: false, },
    inner,
    compare,
    outer,
    latch,
    joined[6],
  ]
  assert_true(float_cycle(rotated, [], limit=17) is None)
  let after = float_cycle(rotated, [], limit=18).unwrap()
  assert_eq(after.counts, [19, 18])
  assert_eq(after.prefix.unwrap().return_pc, 0x100UL)
  // Both returns compare the same counter against EDX. A common
  // condition moves before the fork, without merging the two costs.
  let auto = float_cycle(rotated, [], limit=18, automatic=true).unwrap()
  assert_eq(auto.counts, after.counts)
  assert_true(
    auto.prefix.unwrap().guards.length() > after.prefix.unwrap().guards.length(),
  )
  guard auto.flow is Fork(_, Guarded(a, _), Guarded(b, _)) else {
    fail("lost the two lazy return arms")
  }
  assert_false(a.any(guard_ => b.contains(guard_)))
  let (program, _) = leaf_recovery(auto).unwrap()
  assert_true(program.nodes.all(n => n is Parameter(_) || pure_integer(n)))
  assert_eq(program.nodes.filter(n => n is Parameter(_)).length(), 2)
  // When a branch needs a deep expression that is also the carry
  // result, keep a capture instead of dropping flag recovery entirely.
  let nodes = auto.nodes.copy()
  let mut test_id = 1
  for _ in 0..<14 {
    nodes.push(Bit(test_id, 0))
    test_id = @ir.SLOTS + nodes.length() - 1
  }
  let deep = {
    ..auto,
    nodes,
    flow: Guarded([(test_id, true)], auto.flow),
    outputs: auto.outputs.map(out => {
      if out.target is Register(@ir.CF) {
        { ..out, values: [test_id, test_id], common: true, }
      } else {
        out
      }
    }),
  }
  assert_true(recover_leaf_flags(deep, true) is None)
  let (_, captures) = leaf_recovery(deep).unwrap()
  assert_true(captures.any(out => out.values == [test_id, test_id]))
  // The ESI pointer no longer advances. Proving its PE32 address
  // constant doesn't prove the high bits of the incoming register.
  let fixed = rotated.copy()
  fixed[5] = ssa_block(0x105UL, b"\x41\x39\xd1\x72\xf6", [0x100UL, 0x10aUL])
  let stationary = float_cycle(fixed, [], limit=18, automatic=true).unwrap()
  let words = stationary.nodes.copy()
  words.push(Literal(0xffffffffUL))
  words.push(Bin(And, 6, @ir.SLOTS + words.length() - 1))
  let low = @ir.SLOTS + words.length() - 1
  let outputs = stationary.outputs.filter(out => {
    !(out.target is Register(@ir.OF))
  })
  let slot = outputs.length()
  for id in [6, low] {
    let values = [id, id]
    outputs.push({ target: Register(@ir.OF), values, arms: 0UL, common: true, })
    let plan = { ..stationary, nodes: words, outputs, }
    assert_eq(plan.window().unwrap().frozen.contains(slot), id == low)
    ignore(outputs.pop())
  }
  let direct = float_cycle(rotated, [], limit=21).unwrap()
  assert_eq(direct.prefix.unwrap().return_pc, 0x105UL)
  assert_true(direct.prefix.unwrap().extra >= 0)
  assert_eq(direct.counts, [15, 14])
  assert_eq(direct.completion_lengths(rotated), [15, 19, 14, 18])
  // The taken edge can reach entry immediately while the other
  // edge continues through another block before joining the loop.
  let fork = rotated.copy()
  fork.push(ssa_block(0x10dUL, b"\x40\xeb\xf0", [0x100UL]))
  let both_edges = float_cycle(fork, [], limit=18).unwrap()
  assert_eq(both_edges.counts, [19, 21, 18, 20])
  // The same fixed return can also be reached through both sides
  // of a diamond after the RET. Merge the caller's input values.
  let merged = float_cycle(fork, [], limit=21).unwrap()
  assert_eq(merged.prefix.unwrap().return_pc, 0x105UL)
  assert_eq(merged.counts, direct.counts)
  let lengths = merged.completion_lengths(fork)
  assert_eq(lengths.length(), 6)
  for n in [14, 15, 18, 19, 20, 21] {
    assert_true(lengths.contains(n))
  }
  // An apparent loop with an outstanding return address isn't
  // a completed trip. A jump to a different address is not a latch.
  let broken = rotated.copy()
  broken[4] = ssa_block(21UL, b"\x5e\xe9\xea\x00\x00\x00", [0x105UL])
  broken[6] = ssa_block(23UL, b"\x47\x5e\xe9\xe7\x00\x00\x00", [0x105UL])
  assert_true(float_cycle(broken, [], limit=18) is None)
  broken[4] = outer
  broken[6] = joined[6]
  broken[5] = ssa_block(0x105UL, b"\x83\xc6\x04\x41\x39\xd1\x72\xf4", [
    0x101UL, 0x10dUL,
  ])
  assert_true(float_cycle(broken, [], limit=18) is None)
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
  let both = known.copy()
  both.push(ssa_block(31UL, b"\x47\x5e\xc3", [0x105UL]))
  assert_eq(float_cycle(both, edges, limit=18).unwrap().counts, [20, 18])
  both[6] = ssa_block(23UL, b"\x31\xc0\x74\x04", [31UL, 27UL])
  assert_eq(float_cycle(both, edges, limit=18).unwrap().counts, [21, 18])
  // One old return and two nested stores form a single write
  // interval. Only the reads above the return are outside it.
  let observed = blocks.copy()
  observed[1] = ssa_block(
    64UL,
    b"\x8b\x6c\x24\x10\x8b\x44\x24\x04\xd9\x00\xc3",
    [6UL],
  )
  let steps = edges.copy()
  for i in 1..<steps.length() {
    steps[i] = { ..steps[i], retired: steps[i].retired + 1, }
  }
  let clipped = float_cycle(observed, steps, limit=17).unwrap()
  let (slot, shift, width) = clipped.written.unwrap()
  assert_eq(clipped.spans[slot].low + shift, -8)
  assert_eq(width, 12)
  assert_eq(clipped.spans[slot].high, 12)
  known[6] = ssa_block(23UL, b"\x31\xc0\x74\x04", [31UL, 27UL])
  assert_eq(float_cycle(known, edges, limit=3).unwrap().counts, [18])
  // A nested callee with two return sites occurs twice on one arm.
  let repeated = blocks.copy()
  repeated.append([
    ssa_block(23UL, b"\xe8\x34\x00\x00\x00", [80UL]),
    ssa_block(80UL, b"\x47\xc3", [28UL, 33UL]),
    ssa_block(28UL, b"\xe8\x2f\x00\x00\x00", [80UL]),
    ssa_block(33UL, b"\x5e\xc3", [0x105UL]),
  ])
  let paths = cycle_routes(repeated, [0, 1, 2, 3, 4, 5], 4)
  assert_eq(paths[1], [0, 1, 2, 6, 7, 8, 7, 9, 4, 5])
  assert_eq(float_cycle(repeated, edges, limit=5).unwrap().counts, [24, 18])
  repeated[7] = ssa_block(80UL, b"\x47\xc3", [28UL])
  assert_eq(cycle_routes(repeated, [0, 1, 2, 3, 4, 5], 4).length(), 1)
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

///|
test "binary32 proof intersects arithmetic uses without narrowing checked divisions" {
  let (g, _) = begin_leaf(Map([]), true)
  let x = g.v.add(Parameter(0))
  let y = g.v.add(Parameter(1))
  let z = g.v.add(Parameter(2))
  for id in [x, y, z] {
    g.reals[id] = id
    g.ranges[id] = { unit: -55, top: 24, }
  }
  let product = g.arithmetic(@fp.MUL, x, x, None).unwrap()
  ignore(g.arithmetic(@fp.ADD, product, y, None).unwrap())
  let guards = []
  ignore(g.arithmetic(@fp.DIV, y, z, Some(guards)).unwrap())
  assert_eq(guards.length(), 1)
  let bounds = g.leaf_bounds().unwrap()
  let (a, b) = bounds[x]
  assert_eq(a, 0x2b800000UL)
  assert_eq(a + b, 0x5f000000UL)
  let (c, d) = bounds[y]
  assert_eq(c, 0x0c000000UL)
  assert_eq(c + d, 0x7e800000UL)
  assert_eq(bounds[z], (0x00800000UL, 0x7effffffUL))
  // A second use in a product restricts both inputs even if the
  // same values also occur in checked or comparison-only terms.
  ignore(g.arithmetic(@fp.MUL, y, z, None).unwrap())
  let tight = g.leaf_bounds().unwrap()
  assert_true(tight[y].0 > c && tight[z].0 > 0x00800000UL)
  // Unknown producers cannot be assigned the bounds of a load.
  let w = g.v.add(Parameter(3))
  g.ranges[w] = { unit: -55, top: 24, }
  ignore(g.arithmetic(@fp.ADD, x, w, None).unwrap())
  assert_true(g.leaf_bounds() is None)
}

///|
test "shared factors use the low exponent slack in both product orders" {
  let (g, _) = begin_leaf(Map([]), true)
  let x = g.v.add(Parameter(0))
  let y = g.v.add(Parameter(1))
  let z = g.v.add(Parameter(2))
  for id in [x, y, z] {
    g.reals[id] = id
    g.ranges[id] = { unit: -55, top: 24, }
  }
  let a = g.arithmetic(@fp.MUL, x, y, None).unwrap()
  let b = g.arithmetic(@fp.MUL, z, x, None).unwrap()
  ignore(g.arithmetic(@fp.SUB, a, b, None).unwrap())
  // Checked products don't consume exponent slack.
  let guards = []
  let q = g.arithmetic(@fp.DIV, x, y, Some(guards)).unwrap()
  ignore(g.arithmetic(@fp.MUL, q, z, Some(guards)).unwrap())
  assert_eq(guards.length(), 2)
  let limits = g.leaf_bounds(weighted=true).unwrap()
  // 2^-48 * 2^-32 inputs have a 2^(-71-55) quantum even
  // after cancellation. The old symmetric proof is still available.
  assert_eq(limits[x].0, 0x27800000UL)
  assert_eq(limits[y].0, 0x2f800000UL)
  assert_eq(limits[z].0, 0x2f800000UL)
  assert_eq(g.leaf_bounds().unwrap()[x].0, 0x2b800000UL)
}

///|
test "checked x87 values restart the normal grid proof without narrowing unrelated inputs" {
  let (g, _) = begin_leaf(Map([]), true, check_ranges=true)
  let x = g.v.add(Parameter(0))
  let y = g.v.add(Parameter(1))
  let z = g.v.add(Parameter(2))
  for id in [x, y, z] {
    g.reals[id] = id
    g.ranges[id] = { unit: -55, top: 24, }
  }
  ignore(g.arithmetic(@fp.MUL, x, y, None).unwrap())
  ignore(g.arithmetic(@fp.MUL, z, x, None).unwrap())
  let guards = []
  let q = g.arithmetic(@fp.DIV, y, z, Some(guards)).unwrap()
  assert_eq(g.ranges[q].input_limits(), (0x2b800000UL, 0x28000000UL))
  // A product of two guarded quotients just fits at 2^-126.
  let square = g.arithmetic(@fp.MUL, q, q, Some(guards)).unwrap()
  ignore(g.arithmetic(@fp.MUL, q, y, Some(guards)).unwrap())
  assert_eq(guards.length(), 1)
  assert_true(g.arithmetic(@fp.MUL, square, q, None) is None)
  ignore(g.arithmetic(@fp.MUL, square, q, Some(guards)).unwrap())
  assert_eq(guards.length(), 2)
  // Common subexpression elimination cannot drop a path-local guard.
  let other = []
  assert_eq(g.arithmetic(@fp.DIV, y, z, Some(other)), Some(q))
  assert_eq(other, [guards[0]])
  let limits = g.leaf_bounds(weighted=true).unwrap()
  assert_eq(limits[x].0, 0x27800000UL)
  assert_eq(limits[y].0, 0x2f800000UL)
}

///|
test "a constant quotient can guard a scaled stack index" {
  // mov eax,7 / xor edx,edx / mov ecx,3 / div ecx / fld [esp+edx*4+8]
  let b = ssa_block(
    0UL,
    b"\xb8\x07\x00\x00\x00\x31\xd2\xb9\x03\x00\x00\x00\xf7\xf1\xd9\x44\x94\x08",
    [],
  )
  let (g, s) = begin_leaf(Map([]), true, more_paths=true, long_calls=true)
  assert_true(g.cycle_step(s, b, []))
  assert_eq(g.v.constant(s.regs[0]), Some(2UL))
  assert_eq(g.v.constant(s.regs[2]), Some(1UL))
  assert_eq(g.spans[0].pointer, @ir.SP)
  assert_eq(g.spans[0].low, 12)
  for
    bad in [
      b"\x31\xd2\x31\xc9\xf7\xf1", b"\x31\xd2\xb9\x03\x00\x00\x00\xf7\xf1", b"\xb8\x00\x00\x00\x80\x99\xb9\xff\xff\xff\xff\xf7\xf9",
    ] {
    let (g, s) = begin_leaf(Map([]), true, more_paths=true, long_calls=true)
    assert_false(g.cycle_step(s, ssa_block(0UL, bad, []), []))
  }
  let (a, state) = begin_leaf(Map([]), true, more_paths=true, long_calls=true)
  assert_true(
    a.cycle_step(
      state,
      ssa_block(0UL, b"\xd9\x05\x00\x0c\x00\x00\xd9\x05\x00\x90\x00\x00", []),
      [],
    ),
  )
  assert_eq(a.spans.length(), 2)
}
