// SPDX-License-Identifier: MIT

///|
test "read-only IR walks and SSA renaming visit the same operands in order" {
  let nodes : Array[@ir.Node] = [
    Literal(31UL),
    Parameter(34),
    CodeAddress(38UL),
    Assist(35, 1, 2, 3, 4, 5, 6),
    FloatEval(32, 1, 2, 3, 4, 5),
    FloatMeta(1),
    Float4(37, 1, 2, 3, 4, 5),
    Float4Half(1, false),
    FloatBinary(FAdd, 32, 1, 2),
    Int32ToDouble(1, true),
    SignExtend(1, 16),
    Quotient(1, 2, 3),
    Bin(Add, 1, 2),
    Select(1, 2, 3),
    Bit(1, 39),
    EvenParity(1),
    Auxiliary(1, 2, 3),
    Overflow(1, 2, 3, 31, true),
    Count(Forward, 1),
    Swizzle(1, 2, 3),
    Shuffle(1, 2, 3, 4, 0xffUL),
    Narrow(32, true, 1, 2),
    MoveMask(32, 1, 2),
    PackedShift(Left, 32, 1, 2),
    Lanes(Xor, 32, 1, 2),
    ByteSwap(1, 32),
    Carry(1, 2, 0xffUL, 3),
    Borrow(1, 2, 3),
    CommitIf(1, [(33, 2), (35, 3)]),
    SkipIfZero(1, 34UL),
    TrapIf(1, 35),
    Check(1, 32, true, false),
    Load(1, 32, 8),
  ]
  for node in nodes {
    let inputs = []
    let mapped = []
    node.each_input(id => inputs.push(id))
    ignore(
      map_inputs(node, fn(id) {
        mapped.push(id)
        id
      }),
    )
    assert_eq(inputs, mapped)
    for i, id in inputs {
      assert_eq(id, i + 1)
    }
  }
}
