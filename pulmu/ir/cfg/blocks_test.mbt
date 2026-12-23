// SPDX-License-Identifier: MIT

///|
test "split blocks at back edges and decode both overlapping streams" {
  let image = @ir.Image::new(b"\x90\xff\xc8\x75\xfc\xc3", 0x1000UL)
  let blocks = @cfg.discover(image, [0x1000UL])
  assert_eq(blocks.length(), 3)
  assert_eq(blocks[0].steps.length(), 1)
  assert_eq(blocks[1].steps.length(), 2)
  assert_eq(blocks[1].successors, [0x1001UL, 0x1005UL])
  assert_true(@cfg.two_targets(blocks[1]))
  assert_false(
    @cfg.two_targets({ ..blocks[1], successors: [0x1001UL, 0x1000UL], }),
  )
  // An observed target and the continuation of CALL RAX are still
  // only hints. The actual value of RAX may be different on each call.
  let call = @cfg.discover(@ir.Image::new(b"\xff\xd0\xc3", 0UL), [0UL])[0]
  assert_false(@cfg.two_targets({ ..call, successors: [2UL, 4UL], }))
  let mixed = @ir.Image::new(b"\xb8\x90\x90\x90\x90\xc3", 0UL)
  let split = @cfg.discover(mixed, [0UL, 1UL])
  assert_eq(split.length(), 3)
  assert_eq(split[0].steps.length(), 1)
  assert_eq(split[1].steps.length(), 4)
  assert_eq(split[2].pc, 5UL)
}

///|
test "single block compilation stops before the branch target" {
  let image = @ir.Image::new(b"\x90\xeb\x01\xcc\xc3", 0UL)
  let blocks = @cfg.discover(image, [0UL], follow=false)
  assert_eq(blocks.length(), 1)
  assert_eq(blocks[0].successors, [4UL])
  let trap = @cfg.discover(image, [3UL])
  assert_eq(trap.length(), 1)
  assert_true(trap[0].successors.is_empty())
  assert_true(trap[0].steps[0].event is Some(Breakpoint))
  assert_eq(@cfg.discover(image, [0UL]).length(), 2)
}

///|
test "incremental compilation stops at an installed entry on any edge" {
  let image = @ir.Image::new(b"\x90\x90\x75\xfc\xc3", 0UL)
  let installed = Map([(1UL, true), (4UL, true)])
  let blocks = @cfg.discover(image, [0UL, 1UL, 2UL], installed~)
  assert_eq(blocks.length(), 2)
  assert_eq(blocks[0].steps.length(), 1)
  assert_eq(blocks[0].successors, [1UL])
  assert_eq(blocks[1].successors, [0UL, 4UL])
}
