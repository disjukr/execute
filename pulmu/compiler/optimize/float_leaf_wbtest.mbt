// SPDX-License-Identifier: MIT

///|
test "whole x87 functions require closed returns and observable status" {
  // FLD, FST, FLD1, FCOMPP, FNSTSW, TEST, JP. The longer arm
  // reloads the earlier definition and creates an optional output.
  let head = ssa_block(
    0UL,
    b"\xd9\x01\xd9\x54\x24\x08\xd9\xe8\xde\xd9\xdf\xe0\xf6\xc4\x05\x7a\x08",
    [25UL, 17UL],
  )
  let left = ssa_block(17UL, b"\xc3", [])
  fn right(code : Bytes) -> @cfg.Block {
    ssa_block(25UL, code, [])
  }
  let tail = right(b"\xd9\x44\x24\x08\xd9\x5c\x24\x0c\xc3")
  let plan = float_leaf([head, left, tail], 0UL).unwrap()
  assert_eq(plan.counts, [10, 8])
  assert_eq(plan.comparisons, 1)
  assert_eq(plan.forwarded, 1)
  assert_true(plan.outputs.any(o => o.target is Word(_, 12) && o.arms == 1UL))
  let pair = right(b"\xd9\x44\x24\x08\xd9\x54\x24\x10\xd9\x5c\x24\x0c\xc3")
  let grouped = float_leaf([head, left, pair], 0UL).unwrap()
  for o in grouped.outputs {
    if o.target is Word(_, d) {
      assert_eq(o.arms, if d == 8 { 0UL } else { 1UL })
    }
  }
  assert_true(plan.outputs.any(o => o.target is Word(_, 8) && o.common))
  assert_true(float_leaf([head, left], 0UL) is None)
  assert_true(float_leaf([head, tail], 0UL) is None)
  // Partial overlap, a store outside the stack, a read of C1 before
  // it is killed, an unbalanced stack, a dynamic exit and a cycle.
  for
    code in [
      b"\xd9\x44\x24\x0a\xdd\xd8\xc3", b"\xd9\x01\xd9\x19\xc3", b"\xd9\x01\xd8\xc0\xdf\xe0\xdd\xd8\xc3",
      b"\xd9\x01\xc3", b"\xff\xe0", b"\xeb\xfe",
    ] {
    assert_true(float_leaf([head, left, right(code)], 0UL) is None)
  }
}

///|
test "comparison bits are local to the corresponding leaf return" {
  let (g, s) = begin_leaf(Map([]), false)
  let flags = g.compare(0, 1)
  let lt = g.v.add(FloatBinary(Predicate(1), 32, 0, 1))
  let eq = g.v.add(FloatBinary(Predicate(0), 32, 0, 1))
  s.regs[@ir.FSW] = flags
  let less = g.finish_path(s)
  let equal = g.finish_path(s)
  let greater = g.finish_path(s)
  let plan = g
    .finish_leaf(Fork(lt, less, Guarded([], Fork(eq, equal, greater))), None)
    .unwrap()
  let status = plan.outputs[0]
  assert_true(status.target is Register(@ir.FSW))
  assert_eq(status.values.map(id => g.v.constant(id).unwrap()), [
    0x100UL, 0x4000UL, 0UL,
  ])
}

///|
test "a nonzero multi-bit leaf predicate need not equal one" {
  let (g, s) = begin_leaf(Map([]), false)
  let flags = g.compare(0, 1)
  s.regs[@ir.FSW] = flags
  let taken = g.finish_path(s)
  let missed = g.finish_path(s)
  let plan = g.finish_leaf(Fork(flags, taken, missed), None).unwrap()
  assert_eq(plan.outputs[0].values[0], flags)
  assert_eq(g.v.constant(plan.outputs[0].values[1]), Some(0UL))
}

///|
test "one failed comparison leaves equality unresolved and independent pairs intact" {
  let (g, s) = begin_leaf(Map([]), false)
  let flags = g.compare(0, 1)
  let other = g.v.add(FloatBinary(Predicate(0), 32, 0, 2))
  let lt = g.v.add(FloatBinary(Predicate(1), 32, 0, 1))
  s.regs[@ir.FSW] = flags
  s.regs[@ir.ZF] = other
  let less = g.finish_path(s)
  let rest = g.finish_path(s)
  let plan = g.finish_leaf(Fork(lt, less, rest), None).unwrap()
  assert_true(
    plan.outputs.any(o => {
      o.target is Register(@ir.ZF) && o.common && o.values[0] == other
    }),
  )
  assert_true(
    plan.outputs.any(o => {
      o.target is Register(@ir.FSW) &&
      g.v.constant(o.values[0]) == Some(0x100UL) &&
      g.v.constant(o.values[1]) is None
    }),
  )
}
