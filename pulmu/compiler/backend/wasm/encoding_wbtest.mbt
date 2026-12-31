// SPDX-License-Identifier: MIT

///|
test "only the first adjacent get can share a set, including long indices" {
  let c = Code::new()
  c.set(130)
  c.get(130)
  c.get(130)
  c.set(3)
  c.op(0x0b)
  c.get(3)
  c.set(3)
  c.get(2)
  assert_eq(
    Bytes::from_array(c.bytes[:]),
    b"\x22\x82\x01\x20\x82\x01\x21\x03\x0b\x20\x03\x21\x03\x20\x02",
  )
}

///|
test "single-use scalar expressions stay on the stack until their consumer" {
  let step = @ir.Image::new(b"\x48\x8d\x44\x8b\x08", 0UL).step(0UL)
  let c = Code::new(compact=true, short_access=true)
  c.step(step, 1, 1)
  assert_true(c.stack is None)
  assert_true(c.constants is None)
  assert_true(c.used[1] && c.used[3])
  // The shifted index and both additions need no local.
  for i, node in step.nodes {
    if node is Bin(_, _, _) {
      let id = c.slot(@ir.SLOTS + i)
      assert_true(id >= c.locals.length() || c.locals[id] == -1)
    }
  }
}

///|
test "memory addresses, shared results and PC selectors retain their locals" {
  let s = @ir.Image::new(b"\x48\x03\x44\x8b\x08", 0UL).step(0UL)
  let uses = stack_values(s).unwrap()
  let mut checked = 0
  for i, node in s.nodes {
    match node {
      Check(a, _, _, _) => {
        assert_true(uses[a - @ir.SLOTS] != 1)
        assert_true(uses[i] != 1)
        checked += 1
      }
      Load(_, _, _) => assert_true(uses[i] != 1)
      _ => ()
    }
  }
  assert_eq(checked, 1)
  for (slot, id) in s.writes {
    if slot == 0 {
      assert_true(uses[id - @ir.SLOTS] != 1)
    }
  }
  let branch = @ir.Image::new(b"\x75\x02", 0UL).step(0UL)
  let targets = stack_values(branch).unwrap()
  for (slot, id) in branch.writes {
    if slot == @ir.PC {
      assert_true(targets[id - @ir.SLOTS] != 1)
    }
  }
}

///|
test "sparse slots, split operands and SIMD use distinct dense locals" {
  let c = Code::new(compact=true, paged=true)
  let last = VALUE + @ir.SLOTS - 1
  let pointer = c.slot(@ir.SLOTS + 192)
  c.get(BUDGET)
  c.get(last)
  c.tee(pointer + 1)
  c.set(pointer)
  c.tee(VECTOR)
  c.set(FUEL)
  c.get(pointer + 1)
  c.set(last)
  assert_eq(c.next_local, 10)
  assert_eq(
    Bytes::from_array(c.bytes[:]),
    b"\x20\x04\x20\x05\x22\x06\x21\x07\x22\x08\x21\x09\x20\x06\x21\x05",
  )
  assert_true(c.used[@ir.SLOTS - 1])
  assert_false(c.used[0])
  let helper = Code::new()
  helper.tee(7)
  assert_eq(Bytes::from_array(helper.bytes[:]), b"\x22\x07")
}

///|
test "frame destinations read all swap operands before the first store" {
  let c = Code::new(compact=true, paged=true)
  let writes = FixedArray::make(@ir.SLOTS, 0)
  writes[1] = 1
  writes[2] = 1
  c.sparse = Some(writes)
  c.assign([(1, 2), (2, 1)])
  // Two address/value pairs on the stack. No entry loads, scratch
  // locals or stores until both old values have been read.
  assert_eq(
    Bytes::from_array(c.bytes[:]),
    b"\x20\x00\x20\x00\x29\x03\x10\x20\x00\x20\x00\x29\x03\x08\x37\x03\x10\x37\x03\x08",
  )
  assert_eq(c.next_local, 5)
  assert_false(c.used[1])
  assert_false(c.used[2])
  let start = c.bytes.length()
  // An individual assignment outside the parallel copy also writes
  // the slot and leaves the value on the stack for local.tee.
  c.tee(VALUE + 1)
  c.get(VALUE + 1)
  assert_eq(
    Bytes::from_array(c.bytes[start:]),
    b"\x21\x05\x20\x00\x20\x05\x37\x03\x08\x20\x05\x20\x00\x29\x03\x08",
  )
  assert_false(c.used[1])
  c.get(VALUE + 3)
  assert_true(c.used[3])
}

///|
test "local IDs grow beyond a single LEB without changing the parameter ABI" {
  let c = Code::new(compact=true)
  for i = 0; i < 150; i = i + 1 {
    assert_eq(c.local_index(200 - i), 5 + i)
  }
  c.set(77)
  c.get(FRAME)
  assert_eq(Bytes::from_array(c.bytes[:]), b"\x21\x80\x01\x20\x00")
}

///|
test "a bound PE32 field needs the same base on every incoming path" {
  let reg = @ir.SP
  let s = @ir.SLOTS
  let nodes : Array[@ir.Node] = [
    Literal(0xffffffffUL),
    Literal(0xfffffffcUL),
    Bin(Add, 1, s + 1),
    Bin(And, s + 2, s),
    Bin(Add, s + 3, s + 1),
    Bin(Add, 1, reg),
    Bin(And, s, reg),
    Bin(And, s + 4, s),
  ]
  assert_eq(private_field(nodes, s + 3), Some((1, -4)))
  assert_true(private_field(nodes, s + 2) is None)
  assert_true(private_field(nodes, s + 4) is None)
  assert_true(private_field(nodes, s + 5) is None)
  assert_true(private_field(nodes, reg) is None)
  assert_eq(private_field(nodes, s + 6), Some((reg, 0)))
  assert_true(private_field(nodes, s + 7) is None)
  // Two adjacent loads in a single label do not establish reuse.
  let image = @ir.Image::new(
    b"\x8b\x04\x24\x8b\x54\x24\x04\x89\x44\x24\x08\x89\xfc",
    0UL,
    long_mode=false,
  )
  let blocks : Array[@cfg.Block] = [
    {
      pc: 0UL,
      root: true,
      steps: [image.step(0UL), image.step(3UL)],
      successors: [7UL],
    },
    { pc: 7UL, root: true, steps: [image.step(7UL)], successors: [], },
  ]
  let (blocks, _, _) = @baseline.prepare_region(
    blocks,
    image,
    None,
    flat_data=true,
  )
  let c = Code::new(compact=true, short_access=true, paged=true)
  let writes = c.plan_slots(blocks, sparse=false, profile=None)
  c.bind_fields([blocks[0]], writes)
  assert_true(c.fields is None)
  c.bind_fields(blocks, writes)
  assert_eq(c.fields, Some((reg, 0, 12)))
  // Rebinding and wide accesses cannot extend a proof after the plan.
  c.constants = Some(nodes)
  assert_eq(c.field_offset(s + 6, 4), Some(0))
  assert_true(c.field_offset(s + 6, 16) is None)
  assert_true(c.field_offset(s + 3, 4) is None)
  assert_true(c.field_offset(reg, 4) is None)
  c.aliases = Some(FixedArray::make(nodes.length(), 0))
  assert_true(c.field_offset(s + 6, 4) is None)
  // An alternate entry assigning ESP makes the activation-wide
  // assumption invalid even if the ordinary path skips that label.
  blocks.push({
    pc: 11UL,
    root: true,
    steps: [image.step(11UL)],
    successors: [7UL],
  })
  let other = Code::new(compact=true, short_access=true, paged=true)
  let changed = other.plan_slots(blocks, sparse=false, profile=None)
  other.bind_fields(blocks, changed)
  assert_true(other.fields is None)
}

///|
test "frame placement excludes PC and values written on a self edge" {
  // Read RAX three times, write RCX twice, then loop copying RBX to RDX.
  let image = @ir.Image::new(
    b"\x4c\x89\xd8\x48\x89\xc6\x48\x89\xc3\x48\x89\xc7\x48\x89\xd1\x48\x89\xd1\x48\x89\xda\xeb\xfb",
    0UL,
  )
  let blocks : Array[@cfg.Block] = [
    {
      pc: 0UL,
      root: true,
      steps: [
        image.step(0UL),
        image.step(3UL),
        image.step(6UL),
        image.step(9UL),
        image.step(12UL),
        image.step(15UL),
      ],
      successors: [18UL],
    },
    {
      pc: 18UL,
      root: true,
      steps: [image.step(18UL), image.step(21UL)],
      successors: [18UL],
    },
  ]
  let c = Code::new()
  let dirty = c.plan_slots(blocks, sparse=true, profile=None)
  assert_true(dirty[@ir.PC] > 0)
  assert_false(c.in_frame(@ir.PC))
  assert_true(c.in_frame(0))
  assert_false(c.in_frame(1))
  assert_false(c.in_frame(2))
  assert_true(c.in_frame(6))
  assert_false(c.in_frame(11))
  let plain = Code::new()
  let ordinary = plain.plan_slots(blocks, sparse=false, profile=None)
  assert_true(ordinary[6] > 0)
  assert_false(plain.in_frame(6))
}

///|
test "unprofiled PE32 frame placement counts active entries and protects a self edge" {
  // MOV EAX,ECX on the common entries. MOV EDI,EBX occurs at just
  // two labels. MOV ESI,EDX on the last label can repeat in place.
  let image = @ir.Image::new(
    b"\x89\xc8\x89\xc8\x89\xc8\x89\xc8\x89\xc8\x89\xc8\x89\xc8\x89\xc8\x89\xc8\x89\xdf\x89\xdf\x89\xd6\xeb\xfc\x90",
    0UL,
    long_mode=false,
  )
  let blocks : Array[@cfg.Block] = Array::makei(12, i => {
    let pc = (i * 2).to_uint64()
    let steps = [image.step(pc)]
    if i == 11 {
      steps.push(image.step(24UL))
    }
    {
      pc,
      root: true,
      steps,
      successors: if i == 11 {
        [pc]
      } else {
        [pc + 2UL]
      },
    }
  })
  let c = Code::new()
  let dirty = c.plan_slots(blocks, sparse=true, profile=None, baseline32=true)
  assert_eq(dirty[7], 2)
  assert_eq(dirty[3], 0)
  assert_true(c.in_frame(3) && c.in_frame(7))
  for slot in [0, 1, 2, 6, @ir.PC] {
    assert_false(c.in_frame(slot))
  }
  let plain = Code::new()
  ignore(plain.plan_slots(blocks, sparse=true, profile=None))
  assert_false(plain.in_frame(3) || plain.in_frame(7))
  for i in 0..<9 {
    blocks[i] = { ..blocks[i], steps: [image.step(26UL)], }
  }
  let padded = Code::new()
  ignore(padded.plan_slots(blocks, sparse=true, profile=None, baseline32=true))
  assert_false(padded.in_frame(3) || padded.in_frame(7))
}

///|
test "profiled frame placement changes cold inputs without hiding dirty registers" {
  let image = @ir.Image::new(
    b"\x48\x89\xd1\x48\x89\xd1\x48\x89\xde\xeb\xfb\x90", 0UL,
  )
  let blocks : Array[@cfg.Block] = [
    {
      pc: 0UL,
      root: true,
      steps: [image.step(0UL), image.step(3UL)],
      successors: [6UL],
    },
    {
      pc: 6UL,
      root: false,
      steps: [image.step(6UL), image.step(9UL)],
      successors: [6UL],
    },
    { pc: 11UL, root: true, steps: [image.step(11UL)], successors: [], },
  ]
  for (size, busiest, cold) in [(2, 128, true), (1, 128, false), (2, 16, false)] {
    let row : @ir.BlockWeight = {
      size,
      visits: 1,
      taken: 0,
      samples: 1,
      slow: false,
    }
    let profile = Map([
      (0UL, row),
      (6UL, { ..row, size: 2, }),
      (11UL, { ..row, size: 1, visits: busiest, }),
    ])
    let c = Code::new()
    let dirty = c.plan_slots(blocks, sparse=true, profile=Some(profile))
    assert_eq(c.in_frame(1), cold)
    assert_eq(c.in_frame(2), cold)
    assert_eq(dirty[1], 2)
    assert_eq(dirty[2], 0)
    assert_false(c.in_frame(3))
    assert_false(c.in_frame(6))
    assert_true(dirty[6] > 0)
    assert_false(c.in_frame(@ir.PC))
  }
}

///|
test "only an exact protected stack comparison can kill the preceding add flags" {
  // The immediate and the displacement are deliberately different.
  let image = @ir.Image::new(
    b"\x83\xc1\x01\x3b\x4c\x24\x0c\x72\xf7",
    0UL,
    long_mode=false,
  )
  let (blocks, _, _) = @baseline.prepare_region(
    @cfg.discover(image, [0UL, 3UL], follow=false),
    image,
    None,
    flat_data=true,
  )
  let labels = Map([(0UL, 0), (3UL, 1)])
  let add = blocks[0].steps[0]
  let cmp = blocks[1].steps[0]
  let c = Code::new(compact=true, short_access=true, paged=true)
  let offsets = Map([(3UL, 4)])
  c.stack_fields = Some((offsets, 0, 19))
  assert_true(c.stack_comparison(cmp) is None)
  c.stack_fields = Some((offsets, 0, 20))
  let word = c.stack_comparison(cmp).unwrap()
  fn plan(ptr : Int32?) -> @optimize.ExitFlags? {
    @optimize.exit_flags(add, blocks, labels, blocks[0], leased_word=ptr)
  }
  assert_true(plan(None) is None)
  assert_true(plan(Some(word + 1)) is None)
  let guarded = plan(Some(word)).unwrap()
  assert_true(guarded.leased)
  assert_eq(guarded.late.length(), 6)
  assert_true(guarded.live.any(w => w.0 == 1))
}

///|
test "only private direct callers can share an inlined return block" {
  // A short arm returns to 3. The longer arm calls the same RET at
  // 19 twice, then rejoins 3. The latch at 3 calls the header at 0.
  let image = @ir.Image::new(
    b"\x75\x06\xc3\xe8\xf8\xff\xff\xff\xe8\x06\x00\x00\x00\xe8\x01\x00\x00\x00\xc3\xc3",
    0UL,
    long_mode=false,
  )
  fn block(pc : UInt64, successors : Array[UInt64]) -> @cfg.Block raise {
    { pc, root: pc == 0UL, steps: [image.step(pc)], successors, }
  }
  let body = [
    block(0UL, [8UL, 2UL]),
    block(2UL, [3UL]),
    block(3UL, [0UL]),
    block(8UL, [19UL]),
    block(19UL, [13UL, 18UL]),
    block(13UL, [19UL]),
    block(18UL, [3UL]),
  ]
  let result = forward_loop(body, 3).unwrap()
  assert_eq(result.sources, [0, 1, 3, 4, 5, 4, 6, 2])
  assert_eq(result.labels[3UL], 7)
  assert_eq(result.sites[3], 13UL)
  assert_eq(result.sites[5], 18UL)
  assert_false(result.labels.contains(19UL))
  // A jump into the leaf has no proven return site. A loop inside
  // the secondary arm would also need its own dispatch target.
  body[6] = block(18UL, [19UL])
  assert_true(forward_loop(body, 3) is None)
  body[6] = block(18UL, [8UL])
  assert_true(forward_loop(body, 3) is None)
}
