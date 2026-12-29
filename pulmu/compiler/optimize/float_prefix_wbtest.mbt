// SPDX-License-Identifier: MIT

///|
test "callers merge incoming values and count the selected arm before RET" {
  // Neither the fall-through arm nor the extra PUSH is dead on a
  // failed guard. The call stores three words. The callee reloads
  // the argument and overwrites one of them on both returns.
  let top = ssa_block(0x1100UL, b"\x85\xc0\x75\x04", [0x1108UL, 0x1104UL])
  let next = ssa_block(0x1108UL, b"\x47", [0x1109UL])
  let skip = ssa_block(0x1104UL, b"\x03\x3e\xeb\x01", [0x1109UL])
  let gate = ssa_block(0x1109UL, b"\x3b\x7c\x24\x24\x72\xea", [
    0x10f9UL, 0x110fUL,
  ])
  let site = ssa_block(0x10f9UL, b"\x55\x51\xe8\x00\x10\x00\x00", [0x2100UL])
  let head = ssa_block(
    0x2100UL,
    b"\x8b\x54\x24\x04\xd9\x02\xd9\x54\x24\x08\xd9\xe8\xde\xd9\xdf\xe0\xf6\xc4\x05\x7a\x08",
    [0x211dUL, 0x2115UL],
  )
  let left = ssa_block(0x2115UL, b"\xc2\x08\x00", [])
  let right = ssa_block(
    0x211dUL,
    b"\xd9\x44\x24\x08\xd9\x5c\x24\x0c\xc2\x08\x00",
    [],
  )
  let body = [head, left, right]
  fn build(prefix : Array[@cfg.Block]) -> FloatLeaf? {
    float_leaf(body, head.pc, caller=Some(prefix))
  }
  let plan = build([top, skip, next, gate, site]).unwrap()
  assert_eq(plan.counts, [19, 17])
  assert_eq(plan.forwarded, 4)
  let loop_info = plan.prefix.unwrap()
  assert_eq(loop_info.guards.length(), 1)
  assert_true(loop_info.extra >= @ir.SLOTS)
  assert_eq(loop_info.return_pc, top.pc)
  let first = build([site, top, skip, next, gate]).unwrap()
  assert_eq(first.counts, [14, 12])
  assert_eq(first.prefix.unwrap().return_pc, top.pc)
  // With one predecessor there is no second retirement count.
  let one = build([top, next, gate, site]).unwrap().prefix.unwrap()
  assert_eq(one.guards.length(), 2)
  assert_eq(one.extra, -1)
  let other = ssa_block(0x10f9UL, b"\x55\x51\xe8\x01\x10\x00\x00", [0x2101UL])
  assert_true(build([top, skip, next, gate, other]) is None)
  assert_true(build([top, next, site]) is None)
  let store = ssa_block(0x1104UL, b"\x89\x3e\xeb\x01", [0x1109UL])
  assert_true(build([top, store, next, gate, site]) is None)
}
