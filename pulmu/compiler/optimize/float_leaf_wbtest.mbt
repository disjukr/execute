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
