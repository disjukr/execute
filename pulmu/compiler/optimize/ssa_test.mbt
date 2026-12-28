// SPDX-License-Identifier: MIT

///|
fn sequence(code : Bytes, long_mode~ : Bool = true) -> Array[@ir.Step] {
  let image = @ir.Image::new(code, 0UL, long_mode~)
  let mut pc = 0UL
  let steps = []
  while image.contains(pc) {
    let s = image.step(pc) catch { _ => abort("bad test code") }
    steps.push(s)
    pc = s.next
  }
  steps
}

///|
test "fully masked x87 arithmetic fuses logical rotations and preserves a checked load" {
  // fld dword [rbx] / fld1 / faddp st1,st0 / fxch st1 / fstp st1
  let steps = sequence(b"\xd9\x03\xd9\xe8\xde\xc1\xd9\xc9\xdd\xd9")
  for parts in [@optimize.baseline(steps), @optimize.optimize(steps)] {
    let (end, body) = @optimize.masked_x87(steps, parts, 0).unwrap()
    assert_eq(end, 5)
    assert_eq(body.pc, 0UL)
    assert_eq(body.next, 10UL)
    assert_false(body.nodes.any(n => n is TrapIf(_, _)))
    assert_eq(body.nodes.filter(n => n is Check(_, _, _, _)).length(), 1)
    assert_true(body.nodes.any(n => n is Load(_, 0, 4)))
    for slot in [@ir.FIP, @ir.FDP, @ir.FOP, @ir.FSW, @ir.FTW] {
      assert_true(body.writes.any(w => w.0 == slot))
    }
    assert_true(body.writes.filter(w => w.0 >= @ir.ST).length() < 16)
  }
}

///|
test "masked x87 groups keep ordered reads and commit only the last store" {
  // fild [rbx] / fmul st1 / fadd [rbx+4] / fstp [rbx+8] / fld1
  let steps = sequence(b"\xdb\x03\xd8\xc9\xd8\x43\x04\xd9\x5b\x08\xd9\xe8")
  for parts in [@optimize.baseline(steps), @optimize.optimize(steps)] {
    let (end, body) = @optimize.masked_x87(steps, parts, 0).unwrap()
    assert_eq(end, 4)
    assert_eq(body.next, 10UL)
    assert_false(body.nodes.any(n => n is (TrapIf(_, _) | CommitIf(_, _))))
    assert_eq(body.nodes.filter(n => n is Check(_, _, _, false)).length(), 2)
    assert_eq(body.nodes.filter(n => n is Load(_, 0, 4)).length(), 2)
    assert_eq(body.nodes.filter(n => n is Check(_, _, _, true)).length(), 1)
    assert_eq(body.stores.length(), 1)
    assert_eq(body.stores[0].bytes, 4)
    assert_true(
      body.nodes[body.stores[0].address - @ir.SLOTS] is Check(_, 4, false, true),
    )
  }
}

///|
test "masked x87 groups end before a changed control word or an unrelated suffix" {
  for
    code in [
      b"\xd9\xe8\xdb\xe3", // fld1 / fninit
       b"\xd9\xe8\xd9\x2b", // fld1 / fldcw [rbx]
    ] {
    let steps = sequence(code)
    assert_true(
      @optimize.masked_x87(steps, @optimize.baseline(steps), 0) is None,
    )
  }
}

///|
test "a live SSA value extends to its comparison but unrelated tests start fresh" {
  let add = b"\xd8\x03"
  let mut left = b"\xd9\xe8"
  for _ in 0..<11 {
    left = left + add
  }
  let suffix = b"\xd8\xd9\xdf\xe0\xdd\xd9"
  for wide in [false, true] {
    // No comparison operand is a direct reference to the cut.
    // The old ST0 is used through both arithmetic and a sign change.
    let program = left + add + b"\xd9\xe1\xd9\xee" + suffix
    let steps = sequence(program, long_mode=wide)
    for parts in [@optimize.baseline(steps), @optimize.optimize(steps)] {
      let (end, plan) = @optimize.single_x87(
        steps,
        parts,
        0,
        comparison_tail=true,
      ).unwrap()
      assert_eq(end, 18)
      assert_true(plan.status_before_pop)
      assert_eq(plan.stages.length(), 1)
      assert_eq(plan.stages[0].height, 0)
      let (base, _) = @optimize.single_x87(steps, parts, 0).unwrap()
      assert_eq(base, 12)
    }
    for
      tail in [
        b"\xd9\xe8\xd9\xee" + suffix,
        add + b"\x90" + suffix,
        b"\xd9\x1b\xd9\xe8\xd9\xee" + suffix,
      ] {
      let other = sequence(left + tail, long_mode=wide)
      let (end, plan) = @optimize.single_x87(
        other,
        @optimize.baseline(other),
        0,
        comparison_tail=true,
      ).unwrap()
      assert_eq(end, 12)
      assert_false(plan.status_before_pop)
      assert_eq(plan.stages.length(), 1)
      assert_true(plan.stages[0].exit is Rounded(_, _, _, _))
      assert_eq(plan.values.length(), plan.stages[0].limit)
    }
  }
}

///|
test "both tiers isolate a live x87 result from a following integer suffix" {
  for suffix in [b"\x90", b"\x49\x75\xf9", b"\xeb\x00"] {
    let steps = sequence(b"\xd9\x03\xd8\x43\x04" + suffix)
    for parts in [@optimize.baseline(steps), @optimize.optimize(steps)] {
      let (next, plan) = @optimize.single_x87(steps, parts, 0).unwrap()
      assert_eq(next, 2)
      assert_eq(parts[next].start, 2)
      assert_eq(plan.stages[0].last.next, 5UL)
      assert_true(plan.stages[0].exit is Rounded(_, _, _, _))
      let (stop, body) = @optimize.masked_x87(steps, parts, 0).unwrap()
      assert_eq(stop, 2)
      assert_eq(body.next, 5UL)
    }
  }
}

///|
test "a trace can expose the comparison TOP in AX before committing the pop" {
  // Load 1, add 1 repeatedly, store and pop. Push zero and reload
  // the stored word. A thirteenth instruction compares ST0 with ST1.
  let prefix = b"\xd9\xe8\xd8\x03\xd8\x03\xd8\x03\xd8\x03\xd8\x03\xd8\x03\xd8\x03\xd8\x03\xd9\x1b\xd9\xee\xd9\x03\xd8\xd1"
  for wide in [false, true] {
    let steps = sequence(prefix + b"\xdf\xe0\xdd\xd9", long_mode=wide)
    let parts = @optimize.baseline(steps)
    let (end, plan) = @optimize.single_x87(
      steps,
      parts,
      0,
      comparison_tail=true,
    ).unwrap()
    assert_eq(end, 15)
    assert_true(plan.status_before_pop)
    assert_eq(plan.stages.length(), 2)
    assert_eq(plan.stages[0].count, 10)
    assert_eq(plan.stages[0].height, 0)
    let last = plan.stages[1]
    assert_eq(last.height, 1)
    assert_eq(last.slots[6], last.slots[7])
    assert_eq(last.vacant, 1 << 12)
    assert_true(last.exit is Test(_, _, false))
    let (old, baseline) = @optimize.single_x87(steps, parts, 0).unwrap()
    assert_eq(old, 12)
    assert_false(baseline.status_before_pop)
    for
      tail in [
        b"\x66\x89\xc0\xdd\xd9", b"\xdf\xe0\xdd\xd8", b"\x9b\xdf\xe0\xdd\xd9",
      ] {
      let other = sequence(prefix + tail, long_mode=wide)
      let (at, unmatched) = @optimize.single_x87(
        other,
        @optimize.baseline(other),
        0,
        comparison_tail=true,
      ).unwrap()
      assert_eq(at, 13)
      assert_false(unmatched.status_before_pop)
    }
  }
}

///|
test "an x87 status copy uses the stack left by FCOMP and FCOMPP" {
  // ST2 = 1, ST1 = 0, ST0 = the memory word. FCOMP pops the
  // comparison input. FNSTSW AX then sees TOP-2 before FSTP ST(1).
  let start = b"\xd9\xe8\xd9\xee\xd9\x03"
  let one = start + b"\xd8\xda\xdf\xe0\xdd\xd9"
  // With two pops, ST0 at the copy is the oldest constant. ST(2)
  // lies outside the expression's pushes and needs no incoming tag.
  let two = start + b"\xde\xd9\xdf\xe0\xdd\xda"
  for wide in [false, true] {
    for code in [one, two] {
      let steps = sequence(code, long_mode=wide)
      for parts in [@optimize.baseline(steps), @optimize.optimize(steps)] {
        let (end, plan) = @optimize.single_x87(
          steps,
          parts,
          0,
          comparison_tail=true,
        ).unwrap()
        assert_eq(end, 6)
        assert_true(plan.status_before_pop)
        assert_eq(plan.stages.length(), 1)
        let s = plan.stages[0]
        assert_eq(s.occupied, 0)
        assert_eq(s.count, 6)
        assert_eq(s.last.pc, 10UL)
        // Unrelated observations cannot forbid the register copy.
        // A rejection at that copy must still terminate the group.
        for (pc, count) in [(10UL, 4), (12UL, 6)] {
          let (observed, _) = @optimize.single_x87(
            steps,
            parts,
            0,
            x87=Some(Map([(pc, @ir.X87_REJECTED)])),
            comparison_tail=true,
          ).unwrap()
          assert_eq(observed, count)
        }
        if code == one {
          assert_eq(s.height, 1)
          assert_eq(s.slots[7], s.slots[6])
          assert_eq(s.vacant, (1 << 10) | (1 << 12))
        } else {
          assert_eq(s.height, 0)
          assert_eq(s.slots[1], s.slots[7])
          assert_eq(s.vacant, (1 << 10) | (1 << 12) | (1 << 14))
        }
      }
    }
    // If the copy consumes an incoming ST0, include its entry guard
    // and add its SSA input after the comparison operands.
    let src = sequence(b"\xd9\xe8\xd8\x1b\xdf\xe0\xdd\xd9", long_mode=wide)
    let (_, p) = @optimize.single_x87(
      src,
      @optimize.baseline(src),
      0,
      comparison_tail=true,
    ).unwrap()
    assert_true(p.status_before_pop)
    let last = p.stages[0]
    assert_eq(last.occupied, 1)
    assert_eq(last.height, -1)
    assert_eq(last.limit, p.values.length())
    assert_true(p.values[last.slots[1]] is Source(0))
  }
}

///|
test "binary32 x87 expressions preserve only the last rounding direction" {
  let steps = sequence(b"\xd9\x03\xd9\x43\x04\xde\xc9\xd9\x5b\x08")
  let (end, plan) = @optimize.single_x87(steps, @optimize.baseline(steps), 0).unwrap()
  assert_eq(end, 4)
  let stage = plan.stages[0]
  assert_eq(stage.empty, 0xf000)
  assert_eq(stage.occupied, 0)
  assert_true(stage.arithmetic)
  assert_eq(plan.values.length(), 3)
  assert_eq(stage.slots[7], 2)
  assert_eq(stage.slots[6], 1)
  assert_true(stage.exit is Write(_, _, 2))
  let arithmetic = sequence(b"\xd9\x03\xd8\xc9")
  let (n, rounded) = @optimize.single_x87(
    arithmetic,
    @optimize.baseline(arithmetic),
    0,
  ).unwrap()
  assert_eq(n, 2)
  assert_true(rounded.stages[0].exit is Rounded(2, _, 0, 1))
  // The two transfers can run separately, but never across FLDCW.
  let changed = sequence(b"\xd9\x03\xd9\x2b\xd9\x1b")
  for parts in [@optimize.baseline(changed), @optimize.optimize(changed)] {
    let (load, _) = @optimize.single_x87(changed, parts, 0).unwrap()
    assert_eq(load, 1)
    assert_true(@optimize.single_x87(changed, parts, 1) is None)
    let (store, _) = @optimize.single_x87(changed, parts, 2).unwrap()
    assert_eq(store, 3)
  }
  for
    bytes in [
      b"\xd9\x03\xdb\x3b", // extended store
       b"\xd9\x03\xd9\xf2\xd9\x1b", // tangent
       b"\xd9\x03\xd9\xc7\xd9\x1b", // a live source overlaps a push
    ] {
    let steps = sequence(bytes)
    assert_true(
      @optimize.single_x87(steps, @optimize.baseline(steps), 0) is None,
    )
  }
}

///|
test "x87 transfers across integer instructions and overwriting empty stack cells" {
  for long_mode in [false, true] {
    let steps = sequence(b"\xd9\x03\x90\xd9\x5b\x04\x90\xdd\xd8", long_mode~)
    for parts in [@optimize.baseline(steps), @optimize.optimize(steps)] {
      for i in [0, 2, 4] {
        let (next, expr) = @optimize.single_x87(steps, parts, i).unwrap()
        assert_eq(next, i + 1)
        assert_false(expr.stages[0].arithmetic)
        if i == 4 {
          assert_eq(expr.stages[0].occupied, 1)
          assert_eq(expr.values.length(), 0)
        }
      }
    }
  }
  let steps = sequence(b"\xdd\xd9\xdd\xd8")
  let (_, p) = @optimize.single_x87(steps, @optimize.baseline(steps), 0).unwrap()
  let s = p.stages[0]
  assert_eq(s.occupied, 1)
  assert_eq(s.empty, 0)
  assert_eq(s.vacant, 5)
  assert_eq(s.slots[1], 0)
  assert_eq(s.height, -2)
}

///|
test "isolated x87 arithmetic retains its last rounding or comparison before a suffix" {
  for long_mode in [false, true] {
    // FILD, FDIV, SQRT, FCOMP, interspersed with integer NOPs.
    let steps = sequence(
      b"\xdb\x03\x90\xd8\x73\x08\x90\xd9\xfa\x90\xd8\x5b\x08\x90",
      long_mode~,
    )
    for parts in [@optimize.baseline(steps), @optimize.optimize(steps)] {
      for i in [0, 2, 4, 6] {
        let (next, expr) = @optimize.single_x87(steps, parts, i).unwrap()
        let stage = expr.stages[0]
        assert_eq(next, i + 1)
        assert_eq(stage.arithmetic, i == 2 || i == 4)
        assert_eq(stage.exit is Rounded(_, _, _, _), stage.arithmetic)
        assert_eq(stage.exit is Test(_, _, _), i == 6)
      }
    }
  }
}

///|
test "x87 snapshots cover ordered reads with identical address terms and trims" {
  fn window(code : Bytes, long_mode : Bool) -> @optimize.SingleReads? {
    let steps = sequence(code, long_mode~)
    let (_, expr) = @optimize.single_x87(steps, @optimize.baseline(steps), 0).unwrap()
    @optimize.single_reads(expr.values, 0, expr.stages[0].limit)
  }
  for
    code in [
      b"\xd9\x03\xd8\x43\x08", // base + 8
       b"\x67\xd9\x03\x67\xd8\x43\x08", // wrapped PE32 address
       b"\xd9\x04\x8b\xd8\x44\x8b\x08", // matching scaled index
    ] {
    let group = window(code, true).unwrap()
    assert_eq(group.extent, 12)
    assert_eq(group.loads, [(0, 0, 4), (1, 8, 4)])
  }
  let pe = window(b"\xd9\x03\xd8\x43\x08", false).unwrap()
  assert_eq(pe.segment, @ir.DATA_BASES + 3)
  assert_eq(pe.extent, 12)
  let mixed = window(b"\xdf\x03\xdc\x43\x04\xda\x43\x0c", true).unwrap()
  assert_eq(mixed.extent, 16)
  assert_eq(mixed.loads, [(0, 0, 2), (1, 4, 8), (3, 12, 4)])
  for
    code in [
      b"\xd9\x03\x67\xd8\x43\x08", // different truncations
       b"\xd9\x03\xd8\x46\x08", // different base
       b"\x64\xd9\x03\x64\xd8\x43\x08", // segmented
       b"\xd9\x03\xd8\x43\xfc", // preceding field
       b"\xd9\x03\xd8\x83\xfd\x0f\x00\x00", // extent 4097
       b"\xd9\x03\xd9\x53\x04\xd8\x43\x08", // intervening store
    ] {
    assert_true(window(code, true) is None)
  }
}

///|
test "only a balanced affine address can reuse a translation" {
  fn can_reuse(code : Bytes) -> Bool {
    let parts = @optimize.baseline(
      sequence(code),
      group_stores=true,
      group_reads=true,
    )
    @optimize.repeating_addresses(parts) is Some(_)
  }
  assert_true(can_reuse(b"\x50\x53\x5b\x58\xff\xc9\x75\xf8"))
  assert_true(can_reuse(b"\x48\x89\x03\x48\x8b\x13\xff\xc9\x75\xf6"))
  // Unbalanced stack, load into the next base, truncated base and a locked operation.
  assert_false(can_reuse(b"\x50\x53\x5b\xff\xc9\x75\xf9"))
  assert_false(can_reuse(b"\x48\x89\x03\x48\x8b\x1b\xff\xc9\x75\xf6"))
  assert_false(can_reuse(b"\x89\x03\x89\x5b\x04\x89\xdb\xff\xc9\x75\xf5"))
  assert_false(can_reuse(b"\xf0\x01\x03\x8b\x03\xff\xc9\x75\xf7"))
}

///|
test "a repeat can read whole words written by the same checked group" {
  fn forwards(code : Bytes) -> Bool {
    let parts = @optimize.baseline(
      sequence(code),
      group_stores=true,
      group_reads=true,
    )
    @optimize.repeating_addresses(parts) is Some({ forwarded: Some(_), .. })
  }
  assert_true(forwards(b"\x50\x53\x5b\x58\xff\xc9\x75\xf8"))
  assert_true(forwards(b"\x48\x89\x03\x48\x8b\x13\xff\xc9\x75\xf6"))
  assert_true(
    forwards(b"\x48\x89\x03\x48\x89\x4b\x08\x48\x8b\x13\xff\xc9\x75\xf2"),
  )
  // A partial overwrite, a different root, a later store, and a missing word.
  assert_false(
    forwards(b"\x48\x89\x03\x89\x4b\x04\x48\x8b\x13\xff\xc9\x75\xf3"),
  )
  assert_false(forwards(b"\x48\x89\x03\x48\x8b\x16\xff\xc9\x75\xf6"))
  assert_false(
    forwards(b"\x48\x89\x03\x48\x8b\x13\x48\x89\x0b\xff\xc9\x75\xf3"),
  )
  assert_false(forwards(b"\x48\x89\x03\x48\x8b\x53\x08\xff\xc9\x75\xf5"))
}

///|
test "coalesce indexed scalar operands only while both address inputs agree" {
  let reads = @optimize.baseline(
    sequence(b"\x03\x04\x8b\x03\x44\x8b\x04\x03\x44\x8b\x08"),
    group_reads=true,
  )
  assert_eq(reads.length(), 1)
  assert_true(reads[0].grouped_reads)
  assert_true(reads[0].step.nodes.any(n => n is Check(_, 12, false, false)))
  let stores = @optimize.baseline(
    sequence(b"\x89\x44\x8b\x08\x89\x54\x8b\x04\x89\x04\x8b"),
    group_stores=true,
  )
  assert_eq(stores.length(), 1)
  assert_true(stores[0].grouped_stores)
  assert_eq(stores[0].step.stores.map(s => s.offset), [8, 4, 0])
  for
    bytes in [
      b"\x8b\x0c\x8b\x03\x44\x8b\x04", // index overwritten
       b"\x8b\x1c\x8b\x03\x44\x8b\x04", // base overwritten
       b"\x03\x04\x8b\x03\x44\x4b\x04", // scale differs
       b"\x03\x04\x8b\x03\x44\x93\x04", // index differs
       b"\x03\x04\x8b\x03\x44\x8a\x04", // base differs
       b"\x03\x04\x8b\x67\x03\x44\x8b\x04", // address truncation
       b"\x03\x04\x8b\x65\x03\x44\x8b\x04", // GS
    ] {
    let parts = @optimize.baseline(sequence(bytes), group_reads=true)
    assert_eq(parts.length(), 2)
    assert_false(parts[0].grouped_reads)
  }
  for
    bytes in [
      b"\x89\x04\x8b\x89\x44\x4b\x04", b"\x89\x04\x8b\x89\x44\x93\x04", b"\x89\x04\x8b\x89\x44\x8a\x04",
    ] {
    let parts = @optimize.baseline(sequence(bytes), group_stores=true)
    assert_eq(parts.length(), 2)
    assert_false(parts[0].grouped_stores)
  }
}

///|
test "combine flat PE32 stack runs under one wrapping check" {
  fn group(bytes : Bytes, flat : Bool) -> Array[@optimize.Fragment] {
    let image = @ir.Image::new(bytes, 0UL, long_mode=false)
    let b = @cfg.discover(image, [0UL])[0]
    let (guarded, _) = @optimize.flat_block(b, flat)
    @optimize.baseline(guarded.steps, group_reads=true, group_stores=true)
  }
  let pushes = group(b"\x50\x54\x53\x52", true)
  assert_eq(pushes.length(), 1)
  assert_true(pushes[0].grouped_stores)
  let nodes = pushes[0].step.nodes
  assert_true(
    nodes.any(n => {
      n is Check(a, 16, false, true) &&
      nodes[a - @ir.SLOTS] is Bin(And, _, k) &&
      nodes[k - @ir.SLOTS] is Literal(0xffffffffUL)
    }),
  )
  assert_false(group(b"\x50\x51\x52", false)[0].grouped_stores)
  assert_false(group(b"\x50\x51", true)[0].grouped_stores)
  // A register copy between two stack stores is not a third spill.
  assert_false(group(b"\x50\x89\xc2\x51", true)[0].grouped_stores)
  assert_false(group(b"\x58\x89\xc2\x59\x5b", true)[0].grouped_reads)
  let fields = group(b"\x89\x03\x89\x53\x04\x89\x43\x08\x89\x53\x0c", true)
  assert_false(fields[0].grouped_stores)
  let pops = group(b"\x58\x59\x5b\xc3", true)
  assert_eq(pops.length(), 1)
  assert_true(pops[0].grouped_reads)
  assert_true(pops[0].step.nodes.any(n => n is Check(_, 16, false, false)))
  for
    bytes in [
      b"\x5c\x5b", // POP ESP
       b"\x8b\x03\x64\x8b\x4b\x04", // FS
       b"\x67\x8b\x07\x67\x8b\x4f\x04", // 16-bit address wrap
    ] {
    assert_false(group(bytes, true)[0].grouped_reads)
  }
  let mixed = sequence(b"\x67\x89\x03\x89\x4b\x04")
  assert_false(@optimize.baseline(mixed, group_stores=true)[0].grouped_stores)
}

///|
test "adjacent writes preserve source order and reject extra effects" {
  let code = sequence(b"\x50\x51\x54\x53")
  assert_eq(@optimize.baseline(code).length(), 4)
  let parts = @optimize.baseline(code, group_stores=true)
  assert_eq(parts.length(), 1)
  assert_true(parts[0].grouped_stores)
  assert_eq(parts[0].step.stores.map(s => s.offset), [24, 16, 8, 0])
  assert_true(parts[0].step.nodes.any(n => n is Check(_, 32, false, true)))
  for
    bytes in [
      b"\x50\xff\x33", // a PUSH that reads memory
       b"\x50\xe8\x00\x00\x00\x00", // CALL
       b"\x89\x03\x01\x43\x04", // read-modify-write
       b"\x89\x03\x89\x01", // unrelated base registers
       b"\x89\x03\x89\x43\x08", // gap
       b"\x89\x03\x87\x43\x04", // implicit lock
    ] {
    let pair = @optimize.baseline(sequence(bytes), group_stores=true)
    assert_eq(pair.length(), 2)
    assert_false(pair[0].grouped_stores)
  }
}

///|
test "overwrite flags and fold repeated updates without emitting intermediate values" {
  let steps = sequence(b"\xb8\x0a\x00\x00\x00\x83\xc0\x14\x83\xe8\x05")
  let fragments = @optimize.optimize(steps)
  assert_eq(fragments.length(), 1)
  let s = fragments[0].step
  assert_true(s.nodes.length() < steps[1].nodes.length())
  for n in s.nodes {
    assert_true(n is (Literal(_) | CodeAddress(_)))
  }
  for (slot, id) in s.writes {
    if slot == 0 {
      assert_true(s.nodes[id - @ir.SLOTS] is Literal(25UL))
    }
  }
}

///|
test "bit extraction keeps its immediate index through renaming and folds a known sign" {
  // movzx eax, byte [rbx] / test rax, rax
  let steps = sequence(b"\x0f\xb6\x03\x48\x85\xc0")
  let baseline = @optimize.baseline(steps)[0].step
  assert_true(baseline.nodes.any(n => n is Bit(_, 63)))
  let result = @optimize.optimize(steps)[0].step
  assert_true(
    result.writes.any(p => {
      p.0 == @ir.SF &&
      p.1 >= @ir.SLOTS &&
      result.nodes[p.1 - @ir.SLOTS] is Literal(0UL)
    }),
  )
}

///|
test "live baseline drops overwritten flags and stops before faults and after stores" {
  // add eax,1 / sub eax,5 / mov ecx,[rbx] / xor ecx,ecx / mov [rbx],eax / inc eax
  let steps = sequence(
    b"\x83\xc0\x01\x83\xe8\x05\x8b\x0b\x31\xc9\x89\x03\xff\xc0",
  )
  let parts = @optimize.baseline(steps)
  assert_eq(parts.length(), 4)
  assert_eq(parts[0].end, 2)
  assert_true(
    parts[0].step.nodes.length() <
    steps[0].nodes.length() + steps[1].nodes.length(),
  )
  assert_eq(parts[1].end, 4)
  assert_true(parts[1].step.nodes.any(n => n is Load(_, _, 4)))
  assert_eq(parts[2].step.stores.length(), 1)
  assert_eq(parts[3].start, 5)
}

///|
test "an exit can skip only flags killed before the next possible observation" {
  fn plan(bytes : Bytes) -> @optimize.ExitFlags? {
    let blocks = @cfg.discover(@ir.Image::new(bytes, 0UL), [0UL])
    let labels = Map([])
    for i, b in blocks {
      labels[b.pc] = i
    }
    let step = @optimize.baseline(blocks[0].steps)[0].step
    @optimize.exit_flags(step, blocks, labels, blocks[0])
  }
  // CMP EAX,3 / JE / INC EDX / ADC ESI,EDX / INT3 / ADD EDX,ESI / INT3.
  let both = plan(b"\x83\xf8\x03\x74\x05\xff\xc2\x11\xd6\xcc\x01\xf2\xcc").unwrap()
  assert_true(both.arm is None)
  assert_true(both.live.any(p => p.0 == @ir.CF))
  assert_true(both.late.any(p => p.0 == @ir.OF))
  assert_eq(both.needed, 3)
  // ADC consumes the original carry. A memory source can fault first.
  let one = plan(b"\x83\xf8\x03\x74\x03\x11\xd6\xcc\x13\x0b\xcc").unwrap()
  assert_eq(one.arm, Some(5UL))
  assert_true(one.live.any(p => p.0 == @ir.CF))
  // MOV on the fallthrough kills EAX but CMP never wrote it. Only the
  // taken ADD can discard flags. The fallthrough load can still fault.
  let taken = plan(b"\x83\xf8\x03\x74\x05\x89\xd0\x8b\x03\xcc\x01\xf2\xcc").unwrap()
  assert_eq(taken.arm, Some(10UL))
  assert_eq(taken.needed, 2)
  assert_true(taken.late.any(p => p.0 == @ir.OF))
  assert_true(plan(b"\x83\xf8\x03\xeb\x00\x13\x0b\xcc") is None)
  assert_true(plan(b"\x83\xf8\x03\xeb\x00\x9f\xcc") is None)
  // ADD EAX,3 / JMP / MOV EAX,EDX / ADD EDX,ESI. A copy of the
  // original EAX or a flag consumer before the kill must still see it.
  let killed = plan(b"\x83\xc0\x03\xeb\x00\x89\xd0\x01\xf2\xcc").unwrap()
  assert_true(killed.late.any(p => p.0 == 0))
  let used = plan(b"\x83\xc0\x03\xeb\x00\x89\xc2\x89\xd0\x01\xf2\xcc").unwrap()
  assert_true(used.live.any(p => p.0 == 0))
  let carry = plan(b"\x83\xc0\x03\xeb\x00\x0f\x92\xc1\x01\xf2\xcc").unwrap()
  assert_true(carry.live.any(p => p.0 == @ir.CF))
  assert_true(plan(b"\x83\xc0\x03\xeb\x00\x89\xd0\x8b\x03\x01\xf2\xcc") is None)
  let read = plan(b"\x83\x3b\x03\xeb\x00\x89\xd0\x01\xf2\xcc").unwrap()
  assert_true(read.late.any(p => p.0 == @ir.OF))
}

///|
test "field groups widen the page guard without widening any access" {
  let loads = sequence(b"\x8b\x03\x03\x43\x10\x8b\x53\x20")
  let reads = @optimize.baseline(loads, group_reads=true, group_fields=true)
  assert_eq(reads.length(), 1)
  let access = reads[0].step.nodes.filter(n => {
    n is Check(_, _, _, _) || n is Load(_, _, _)
  })
  assert_true(
    access
    is [
      Check(_, 36, false, false),
      Load(a, 0, 4),
      Load(b, 16, 4),
      Load(c, 32, 4),
    ] &&
    a == b &&
    b == c,
  )
  let stores = @optimize.baseline(
    sequence(b"\x89\x43\x20\x89\x53\x10\x89\x0b"),
    group_stores=true,
    group_fields=true,
  )
  assert_eq(stores.length(), 1)
  assert_true(stores[0].step.nodes.any(n => n is Check(_, 36, false, true)))
  assert_eq(stores[0].step.stores.map(s => (s.offset, s.bytes)), [
    (32, 4),
    (16, 4),
    (0, 4),
  ])
  for
    bytes in [
      b"\x8b\x03\x8b\x8b\xfd\x0f\x00\x00", b"\x89\x83\xfd\x0f\x00\x00\x89\x03",
    ] {
    let parts = @optimize.baseline(
      sequence(bytes),
      group_reads=true,
      group_stores=true,
      group_fields=true,
    )
    assert_eq(parts.length(), 2)
  }
}

///|
test "baseline groups contained reads but keeps all widths, offsets and fault boundaries" {
  // MOV RAX,[RDX] / ADD AL,[RDX+7] / ADD RAX,[RDX] / MOV ECX,[RDX+9]
  let parts = @optimize.baseline(
    sequence(b"\x48\x8b\x02\x02\x42\x07\x48\x03\x02\x8b\x4a\x09"),
    group_reads=true,
  )
  assert_eq(parts.length(), 2)
  assert_eq(parts[0].end, 3)
  assert_true(parts[0].grouped_reads)
  let accesses = parts[0].step.nodes.filter(n => {
    n is Check(_, _, _, _) || n is Load(_, _, _)
  })
  assert_true(
    accesses
    is [Check(_, 8, false, false), Load(a, 0, 8), Load(b, 7, 1), Load(c, 0, 8)] &&
    a == b &&
    b == c,
  )
  // Changed base, negative offset, address-size override, locked write.
  for
    code in [
      b"\x48\x8b\x12\x48\x03\x02", b"\x48\x8b\x02\x02\x42\xff", b"\x48\x8b\x02\x67\x8b\x0a",
      b"\x48\x8b\x02\xf0\x48\xff\x02",
    ] {
    let parts = @optimize.baseline(sequence(code), group_reads=true)
    assert_eq(parts.length(), 2)
    assert_false(parts[0].grouped_reads)
  }
}

///|
test "baseline combines field loads across pure arithmetic with unchanged address inputs" {
  // MOV EAX,[RBX] / INC EAX / ADD EAX,[RBX+4] / SHL EAX,1 / XOR EAX,[RBX+8]
  let parts = @optimize.baseline(
    sequence(b"\x8b\x03\xff\xc0\x03\x43\x04\xd1\xe0\x33\x43\x08"),
    group_reads=true,
  )
  assert_eq(parts.length(), 1)
  assert_true(parts[0].grouped_reads)
  let accesses = parts[0].step.nodes.filter(n => {
    n is Check(_, _, _, _) || n is Load(_, _, _)
  })
  assert_true(
    accesses
    is [Check(_, 12, false, false), Load(a, 0, 4), Load(b, 4, 4), Load(c, 8, 4)] &&
    a == b &&
    b == c,
  )
  for
    code in [
      b"\x8b\x03\xff\xc3\x03\x43\x04", // INC EBX
       b"\x8b\x04\x8b\xff\xc1\x03\x44\x8b\x04", // INC ECX changes index
       b"\x8b\x03\x89\x43\x04\x03\x43\x04", // intervening store
       b"\x8b\x03\xf7\xf1\x03\x43\x04", // division may trap
    ] {
    let split = @optimize.baseline(sequence(code), group_reads=true)
    assert_false(split[0].grouped_reads)
  }
}

///|
test "an accumulating field read can check its invariant address before the loop" {
  // ADD EAX,[RBX] / INC EAX / ADD EAX,[RBX+4] / SUB EAX,2 /
  // ADD EAX,[RBX+8] / DEC ECX / JNZ
  let parts = @optimize.baseline(
    sequence(
      b"\x03\x03\xff\xc0\x03\x43\x04\x83\xe8\x02\x03\x43\x08\xff\xc9\x75\xef",
    ),
    group_reads=true,
  )
  assert_eq(parts.length(), 1)
  assert_true(parts[0].grouped_reads)
  assert_true(@optimize.cycle(parts[0].step) is Some(plan) && plan.header > 0)
}

///|
test "a reduced store cycle needs one invariant checked destination" {
  fn plan(code : Bytes) -> (@ir.Step, @optimize.Cycle)? {
    let steps = sequence(code)
    let parts = @optimize.baseline(steps, group_stores=true, group_fields=true)
    @optimize.store_cycle(steps, parts)
  }
  // Store three successive values of EAX at descending offsets.
  let body = plan(
    b"\x89\x43\x08\xff\xc0\x89\x43\x04\xff\xc0\x89\x03\xff\xc9\x75\xf0",
  )
  guard body is Some((s, cycle)) else { fail("no back edge") }
  assert_eq(s.stores.map(w => w.offset), [8, 4, 0])
  assert_true(s.stores.all(w => w.address == s.stores[0].address))
  assert_true(cycle.carry.any(w => w.0 == 0))
  // Independent pointer, changed pointer, intervening read, stack movement.
  assert_true(plan(b"\x89\x03\x89\x43\x04\x89\x02\xff\xc9\x75\xf5") is None)
  assert_true(plan(b"\x89\x03\x89\x43\x04\xff\xc3\xff\xc9\x75\xf5") is None)
  assert_true(plan(b"\x89\x03\x89\x43\x04\x8b\x13\xff\xc9\x75\xf5") is None)
  assert_true(plan(b"\x50\x53\xff\xc9\x75\xfa") is None)
}

///|
test "store groups use the right register version across arithmetic and register swaps" {
  // MOV [RBX],EAX / INC EAX / MOV [RBX+4],EAX / XCHG EAX,EDX / MOV [RBX+8],EAX
  let parts = @optimize.baseline(
    sequence(b"\x89\x03\xff\xc0\x89\x43\x04\x92\x89\x43\x08"),
    group_stores=true,
  )
  assert_eq(parts.length(), 1)
  assert_true(parts[0].grouped_stores)
  assert_eq(parts[0].step.stores.map(s => s.offset), [0, 4, 8])
  assert_true(parts[0].step.nodes.any(n => n is Check(_, 12, false, true)))
  for
    code in [
      b"\x89\x03\xff\xc3\x89\x43\x04", b"\x89\x04\x8b\xff\xc1\x89\x44\x8b\x04", b"\x89\x03\x8b\x13\x89\x43\x04",
      b"\x89\x03\xf7\xf1\x89\x43\x04", b"\x50\x48\x89\xcc\x53",
    ] {
    let split = @optimize.baseline(sequence(code), group_stores=true)
    assert_false(split[0].grouped_stores)
  }
}

///|
test "baseline guards a whole stack restore up to RET and respects replacement stack pointers" {
  let parts = @optimize.baseline(
    sequence(b"\x5b\x41\x5c\x5f\xc3"),
    group_reads=true,
  )
  assert_eq(parts.length(), 1)
  assert_true(parts[0].grouped_reads)
  let moves = parts[0].step.nodes.filter(n => {
    n is Check(_, _, _, _) || n is Load(_, _, _)
  })
  assert_true(
    moves
    is [
      Check(@ir.SP, 32, false, false),
      Load(a, 0, 8),
      Load(b, 8, 8),
      Load(c, 16, 8),
      Load(d, 24, 8),
    ] &&
    a == b &&
    b == c &&
    c == d,
  )
  let swapped = @optimize.baseline(sequence(b"\x5c\x5b\xc3"), group_reads=true)
  assert_eq(swapped.length(), 2)
  assert_false(swapped[0].grouped_reads)
  assert_true(swapped[1].grouped_reads)
}

///|
test "retain the previous state on a fault, including a dead load" {
  let steps = sequence(b"\x48\xff\xc0\x8b\x0b\x31\xc9\x89\x03")
  let fragments = @optimize.optimize(steps)
  assert_eq(fragments.length(), 3)
  assert_eq(fragments[1].start, 1)
  assert_eq(fragments[1].end, 3)
  let node = fragments[1].step
  assert_true(node.nodes.iter().any(n => n is Check(_, 4, false, false)))
  assert_true(node.nodes.iter().any(n => n is Load(_, _, 4)))
  assert_eq(fragments[2].step.stores.length(), 1)
}

///|
test "two XCHG instructions cancel with parallel assignments" {
  let steps = sequence(b"\x48\x91\x48\x91")
  let s = @optimize.optimize(steps)[0].step
  assert_eq(s.writes.length(), 1)
  assert_eq(s.writes[0].0, @ir.PC)
}

///|
test "constant branch after a narrow load keeps the load and its access check" {
  // movzx eax,byte [rbx] / cmp eax,256 / jb target
  let steps = sequence(b"\x0f\xb6\x03\x3d\x00\x01\x00\x00\x72\x02")
  let s = @optimize.optimize(steps)[0].step
  assert_true(s.nodes.iter().any(n => n is Check(_, 1, false, false)))
  assert_true(s.nodes.iter().any(n => n is Load(_, _, 1)))
  assert_false(s.nodes.iter().any(n => n is Select(_, _, _)))
  assert_true(@cfg.fixed_target(s) is Some(12UL))
}

///|
test "sign extension consumes only the source field and keeps scalar read groups" {
  let reads = sequence(b"\x48\x0f\xbe\x03\x48\x0f\xbf\x4b\x04\x48\x63\x53\x08")
  let parts = @optimize.baseline(reads, group_reads=true, group_fields=true)
  assert_eq(parts.length(), 1)
  assert_true(parts[0].grouped_reads)
  assert_eq(parts[0].step.nodes.filter(n => n is SignExtend(_, _)).length(), 3)
  for (w, sign) in [(8, 0x80UL), (16, 0x8000UL), (32, 0x80000000UL)] {
    assert_eq(@ir.sign_extend(sign, w), 0UL - sign)
    assert_eq(@ir.sign_extend(sign.lnot(), w), sign - 1UL)
  }
  let s = @optimize.optimize(sequence(b"\x48\x0f\xbe\xc1\x48\x63\xc0"))[0].step
  assert_true(s.nodes.filter(n => n is SignExtend(_, _)) is [SignExtend(1, 8)])
}

///|
test "reading a just written field bypasses the rest of the register" {
  for
    bytes in [
      b"\x88\xc8\x0f\xb6\xc0", // mov al,cl / movzx eax,al
       b"\x88\xcc\x0f\xb6\xc4", // mov ah,cl / movzx eax,ah
       b"\x66\x89\xc8\x0f\xb7\xc0", // mov ax,cx / movzx eax,ax
       b"\x88\xd0\x88\xc8\x0f\xb6\xc0", // overwrite AL twice
    ] {
    let steps = sequence(bytes)
    for parts in [@optimize.baseline(steps), @optimize.optimize(steps)] {
      let nodes = parts[0].step.nodes
      assert_true(nodes.filter(n => n is Bin(_, _, _)) is [Bin(And, 1, _)])
    }
  }
  // AH still belongs to the incoming RAX after an AL write.
  let steps = sequence(b"\x88\xc8\x0f\xb6\xc4")
  for parts in [@optimize.baseline(steps), @optimize.optimize(steps)] {
    assert_true(parts[0].step.nodes.any(n => n is Bin(Shr, _, _)))
  }
}

///|
test "immediates coalesce only within the observed arithmetic width" {
  // Forget flags with xor edx,edx. The second pair widens before the
  // subtraction, so a carry out of bit 31 must first be discarded.
  for
    (bytes, count) in [
      (b"\x48\x83\xc0\x13\x48\x83\xe8\x13\x31\xd2", 0),
      (b"\x83\xc0\x13\x83\xe8\x13\x31\xd2", 0),
      (b"\x83\xc0\x13\x48\x83\xe8\x13\x31\xd2", 2),
      (b"\x83\xc0\x13\x83\xe8\x14\x31\xd2", 1),
    ] {
    let steps = sequence(bytes)
    for parts in [@optimize.baseline(steps), @optimize.optimize(steps)] {
      let nodes = parts[0].step.nodes
      assert_eq(nodes.filter(n => n is Bin(Add | Sub, _, _)).length(), count)
    }
  }
}

///|
test "alignment and disjoint masks survive integer calculations" {
  // and rax,-16 / add rax,8 / test al,7 / jz target
  let steps = sequence(b"\x48\x83\xe0\xf0\x48\x83\xc0\x08\xa8\x07\x74\x01")
  let s = @optimize.optimize(steps)[0].step
  assert_true(@cfg.fixed_target(s) is Some(13UL))
}

///|
test "carry address facts only through successful accesses within a basic block" {
  // and rbx,-16 / mov eax,[rbx] / movdqu xmm0,[rbx] / mov edx,[rbx+13]
  let steps = sequence(b"\x48\x83\xe3\xf0\x8b\x03\xf3\x0f\x6f\x03\x8b\x53\x0d")
  let parts = @optimize.optimize(steps)
  assert_eq(parts.length(), 4)
  assert_eq(parts[1].single_page.length(), 1)
  assert_eq(parts[2].single_page.length(), 1)
  assert_eq(parts[3].single_page.length(), 0)
  // A jump or a replacement of the base destroys the proof.
  for
    bytes in [
      b"\x48\x83\xe3\xf0\xeb\x00\x8b\x03", b"\x48\x83\xe3\xf0\x48\x89\xd3\x8b\x03",
    ] {
    let split = @optimize.optimize(sequence(bytes))
    assert_eq(split[split.length() - 1].single_page.length(), 0)
  }
}

///|
test "x87 constants preserve the physical extended cell after a single popping store" {
  for long_mode in [false, true] {
    for code in [b"\xd9\xeb\xdd\x1b", b"\xd9\xeb\xd9\x1b"] {
      let steps = sequence(code, long_mode~)
      for parts in [@optimize.baseline(steps), @optimize.optimize(steps)] {
        let (next, plan) = @optimize.single_x87(steps, parts, 0).unwrap()
        assert_eq(next, 2)
        assert_eq(plan.values.length(), 0)
        assert_eq(plan.stages.length(), 1)
        let s = plan.stages[0]
        assert_true(s.exit is WriteConstant(_, _, 3))
        assert_eq(s.empty, 0xc000)
        assert_eq(s.vacant, 0x4000)
        assert_eq(s.height, 0)
      }
    }
    for
      code in [
        b"\xd9\xeb", b"\xd9\xeb\xdd\x13", b"\xd9\xeb\xdb\x1b", b"\xd9\xeb\xdb\x3b",
        b"\xd9\xeb\xd9\xe0\xdd\x1b", b"\xd9\xeb\xd8\xcb\xdd\x1b", b"\xd9\xeb\x90\xdd\x1b",
      ] {
      let steps = sequence(code, long_mode~)
      assert_true(
        @optimize.single_x87(steps, @optimize.baseline(steps), 0) is None,
      )
    }
  }
}
