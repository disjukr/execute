// SPDX-License-Identifier: MIT

///|
test "a form binds displacements, registers, immediates and the wrapped next PC separately" {
  let out = FixedArray::make(WORDS, 0UL)
  fn shape(op : @x86.Op) -> UInt64 {
    bind(out, { op, bits: 32, len: 6, locked: false, }, 0xfffffffeUL, false)
  }
  let reg_move = shape(Move(Reg(3), Reg(4)))
  assert_eq(out[REGISTERS], 0x403UL)
  assert_eq(shape(Move(Reg(6), Imm(0x12345678UL))), reg_move)
  assert_eq(out[REGISTERS], 0xff06UL)
  assert_eq(out[IMMEDIATE], 0x12345678UL)
  assert_eq(out[NEXT], 4UL)
  let a : @x86.Address = {
    base: 5,
    index: 3,
    shift: 2,
    displacement: -9,
    address_bits: 32,
    segment: FS,
  }
  let read = shape(Move(Reg(3), Mem(a)))
  assert_true(read != reg_move)
  assert_eq(out[ADDRESS], 0xfffffff718220305UL)
  assert_eq(
    shape(Move(Reg(6), Mem({ ..a, segment: ES, base: -1, index: -1, }))),
    read,
  )
  assert_eq(out[ADDRESS], 0xfffffff77822ffffUL)
  ignore(shape(Jump(-5)))
  assert_eq(out[IMMEDIATE], 0xffffffffUL)
}

///|
test "aliased byte updates, implicit registers and bit string addressing select distinct forms" {
  fn shape(op : @x86.Op) -> UInt64 {
    bind(
      FixedArray::make(WORDS, 0UL),
      { op, bits: 8, len: 3, locked: false, },
      0UL,
      true,
    )
  }
  assert_true(
    shape(ExchangeAdd(High(2), Reg(2))) != shape(ExchangeAdd(High(2), Reg(1))),
  )
  assert_true(
    shape(CompareExchange(Reg(0), Reg(2))) !=
    shape(CompareExchange(Reg(1), Reg(2))),
  )
  assert_true(shape(Pop(Reg(4))) != shape(Pop(Reg(5))))
  assert_true(
    shape(BitTest(SetBit, Reg(3), Imm(1UL))) !=
    shape(BitTest(SetBit, Reg(3), Reg(1))),
  )
  assert_eq(
    shape(Vex(Rearrange(0UL, 1UL, 2UL, 3UL), Xmm(1), 2, Xmm(3), true)),
    shape(Vex(Rearrange(8UL, 9UL, 10UL, 11UL), Xmm(3), 3, Xmm(1), true)),
  )
}
