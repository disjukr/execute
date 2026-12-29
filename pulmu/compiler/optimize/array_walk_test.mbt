// SPDX-License-Identifier: MIT

///|
test "a counted array walk keeps independent byte limits and an invariant descriptor" {
  // [rsi+rdx] -> eax, add [rbx], store [rsi], add rsi,4,
  // compare updated cursor against [rbx+8].
  let b = sequence(
    b"\x8b\x04\x16\x03\x03\x89\x06\x48\x83\xc6\x04\x48\x3b\x73\x08\x72\xef",
  )
  let p = @optimize.array_walk(b).unwrap()
  assert_eq(p.distance, 4)
  assert_eq(p.spans.length(), 3)
  assert_eq(p.spans[0].stride, 4)
  assert_eq(p.spans[1].stride, 0)
  assert_eq(p.spans[1].high, 16)
  assert_eq(p.spans[2].rights, 2)
  assert_eq(p.spans[2].stride, 4)
  assert_eq(p.fields[0], Some((0, 0)))
  assert_eq(p.fields[1], Some((1, 0)))
  assert_eq(p.fields[3], None)
  assert_eq(p.fields[4], Some((1, 8)))
  assert_false(p.partial)
  let back = sequence(
    b"\x8b\x04\x16\x03\x03\x89\x06\x48\x83\xee\x04\x48\x3b\x73\x08\x77\xef",
  )
  assert_eq(@optimize.array_walk(back).unwrap().spans[2].stride, -4)
}

///|
test "array walks reject a replaced pointer, narrow update, second definition and interlocked store" {
  for
    code in [
      b"\x8b\x04\x16\x03\x03\x89\x06\x48\x8b\x36\x48\x3b\x73\x08\x72\xf0", b"\x8b\x04\x16\x03\x03\x89\x06\x83\xc6\x04\x48\x3b\x73\x08\x72\xf0",
      b"\x8b\x04\x16\x03\x03\x89\x06\x48\x83\xc6\x04\x48\xff\xc6\x48\x3b\x73\x08\x72\xec",
      b"\x8b\x04\x16\x03\x03\xf0\x01\x06\x48\x83\xc6\x04\x48\x3b\x73\x08\x72\xee",
    ] {
    assert_true(@optimize.array_walk(sequence(code)) is None)
  }
}

///|
test "an access following an induction update uses its new displacement on the first trip" {
  let steps = sequence(
    b"\x48\x83\xc6\x04\x8b\x04\x16\x03\x03\x89\x06\x48\x3b\x73\x08\x72\xef",
  )
  let p = @optimize.array_walk(steps).unwrap()
  assert_eq(p.spans[0].low, 4)
  assert_eq(p.spans[2].low, 4)
  assert_eq(p.spans[2].high, 8)
}

///|
test "partial array proof retains a data-dependent index and covers the in-place update" {
  // Load the cursor, read the indexed word, add it to the next
  // field, then store both results and advance the output by eight.
  let steps = sequence(
    b"\x8b\x0b\x0f\xbf\x04\x4a\x01\x43\x04\x8b\x73\x04\x89\x37\x89\x47\x04\x48\x83\xc7\x08\x83\xed\x01\x75\xe6",
  )
  assert_true(@optimize.array_walk(steps) is None)
  let plan = @optimize.array_walk(steps, partial=true).unwrap()
  assert_true(plan.partial)
  assert_eq(plan.spans.length(), 2)
  assert_eq(plan.spans[0].rights, 3)
  assert_eq(plan.spans[0].high, 8)
  assert_eq(plan.spans[1].stride, 8)
  assert_eq(plan.spans[1].high, 8)
  assert_eq(plan.fields[0], Some((0, 0)))
  assert_eq(plan.fields[1], None)
  assert_eq(plan.fields[2], Some((0, 4)))
  assert_eq(plan.fields[4], Some((1, 0)))
  assert_eq(plan.fields[5], Some((1, 4)))
}

///|
test "a partial range cannot authorize a dynamic, narrowed or locked write" {
  for
    code in [
      b"\x8b\x0b\x0f\xbf\x04\x4a\x01\x43\x04\x8b\x73\x04\x89\x37\x89\x47\x04\x48\x01\xc7\x83\xed\x01\x75\xe7",
      b"\x8b\x0b\x0f\xbf\x04\x4a\x01\x43\x04\x8b\x73\x04\x89\x37\x89\x47\x04\x83\xc7\x08\x83\xed\x01\x75\xe7",
      b"\x8b\x0b\x0f\xbf\x04\x4a\xf0\x01\x43\x04\x8b\x73\x04\x89\x37\x89\x47\x04\x48\x83\xc7\x08\x83\xed\x01\x75\xe5",
    ] {
    assert_true(@optimize.array_walk(sequence(code), partial=true) is None)
  }
}

///|
test "a split loop can use a full array trip without swallowing interior entries" {
  let code = b"\x8b\x0b\x0f\xbf\x04\x4a\x01\x43\x04\x8b\x73\x04\x89\x37\x89\x47\x04\x48\x83\xc7\x08\x83\xed\x01\x75\xe6"
  fn plan(
    base : UInt64,
  ) -> (Array[@cfg.Block], Map[Int32, @optimize.ArrayWalk]) {
    let image = @ir.Image::new(code, base, long_mode=true)
    let blocks = @cfg.discover(
      image,
      [base + 12UL, base, base + 2UL],
      follow=false,
    )
    @optimize.close_array_walks(blocks)
  }
  let (blocks, walks) = plan(0x2000UL)
  assert_eq(walks.length(), 1)
  assert_true(walks[1].partial)
  assert_eq(blocks.length(), 3)
  assert_true(blocks.all(b => b.root))
  assert_eq(blocks[1].steps.length(), 9)
  assert_eq(blocks[1].successors, blocks[0].successors)
  assert_eq(blocks[0].pc, 0x200cUL)
  assert_eq(blocks[0].steps.length(), 5)
  assert_eq(blocks[2].pc, 0x2002UL)
  assert_eq(blocks[2].steps.length(), 3)
  assert_eq(blocks[2].successors, [0x200cUL])
  let (crossing, other) = plan(0x2ff4UL)
  assert_true(other.is_empty())
  assert_eq(crossing[1].steps.length(), 1)
  // A fallthrough edge alone is insufficient. Another instruction
  // stream, even on the same page, can start at that byte.
  let broken = @cfg.discover(
    @ir.Image::new(code, 0x2000UL, long_mode=true),
    [0x2000UL, 0x2002UL, 0x200cUL],
    follow=false,
  )
  broken[0] = { ..broken[0], successors: [0x200cUL], }
  let (_, incomplete) = @optimize.close_array_walks(broken)
  assert_true(incomplete.is_empty())
}
