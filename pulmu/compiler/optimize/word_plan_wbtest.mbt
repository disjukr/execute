// SPDX-License-Identifier: MIT

///|
test "dword proofs distinguish truncated consumers, 64-bit counts and sign extension" {
  let root = @ir.SLOTS
  let s : @ir.Step = {
    pc: 0UL,
    next: 1UL,
    writes: [],
    stores: [],
    branches: false,
    barrier: false,
    event: None,
    x87: None,
    rmw: None,
    nodes: [
      Literal(0xffffffffUL),
      Bin(And, 0, root), // 1 fits, sign unknown
      Literal(1UL),
      Bin(Add, root + 1, root + 2), // 3 might carry out
      Bin(And, root + 3, root),
      Literal(32UL),
      Bin(Shl, 1, root + 5),
      Literal(64UL),
      Bin(Shl, 1, root + 7),
      Bin(Shr, 0, root + 2), // 9 high bits can enter the low dword
      Bin(Shr, root + 1, root + 2),
      Bin(Sar, root + 1, root + 2), // 11 dword bit 31 differs from bit 63
      SignExtend(0, 32),
      Bin(Sar, root + 12, root + 2),
      Bin(Eq, root + 1, root + 3),
      Bin(Lt, root + 4, root + 1),
      Bit(0, 32),
      Bit(0, 31),
      CodeAddress(0UL),
      Select(root + 18, root + 1, root),
      Bin(Shl, root + 1, 2),
      Literal(31UL),
      Bin(And, 2, root + 21),
      Bin(Shl, root + 1, root + 22),
    ],
  }
  let plan = word_plan(s).unwrap()
  for i in [1, 3, 4, 8, 10, 12, 13, 15, 17, 22, 23] {
    assert_true(plan.low[i])
  }
  for i in [6, 9, 11, 14, 16, 18, 19, 20] {
    assert_false(plan.low[i])
  }
  for i in [1, 4, 10, 15, 17, 22] {
    assert_true(plan.full[i])
  }
  for i in [3, 12, 13, 18, 23] {
    assert_false(plan.full[i])
  }
}
