// SPDX-License-Identifier: MIT

///|
test "additive loops divide the triangular term before wrapping a 64-bit product" {
  let plan = induction([AluReg(Add, 0, 1, 64), Unary(Dec, 1, 64)]).unwrap()
  let v = FixedArray::make(16, 0UL)
  for
    (n, sum) in [
      (0x4000000000000000UL, 0xe000000000000000UL),
      (0x4000000000000001UL, 0x9fffffffffffffffUL),
    ] {
    v[0] = 0UL
    v[1] = 0xffffffffffffffffUL
    assert_eq(plan.skip(v, n + 1UL), n)
    assert_eq(v[1], 0xffffffffffffffffUL - n)
    // Summing -1 through -n gives -n(n+1)/2 modulo 2^64.
    assert_eq(v[0], sum)
  }
}

///|
test "reject cyclic inputs, carried flags, width changes and faulting operands" {
  let dec = Action::Unary(Dec, 1, 32)
  assert_true(induction([AluReg(Add, 0, 1, 64), dec]) is None)
  assert_true(
    induction([AluReg(Add, 0, 2, 64), Unary(Inc, 2, 64), dec]) is None,
  )
  assert_true(induction([AluReg(Add, 0, 0, 64), dec]) is None)
  assert_true(
    induction([AluImm(Add, 0, 1UL, 32), Unary(Inc, 0, 64), dec]) is None,
  )
  assert_true(induction([MoveIf(2, 0, 2, 32), dec]) is None)
  assert_true(induction([Load(0UL, 0, 2, 0UL, 8), dec]) is None)
}
