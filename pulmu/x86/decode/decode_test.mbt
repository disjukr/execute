// SPDX-License-Identifier: MIT

///|
test "two and three byte VEX forms preserve the register and address extensions" {
  let xor = @decode.decode(b"\xc5\xed\xef\xcb", 0)
  assert_eq(xor.op, Vex(Integer(Xor), Xmm(1), 2, Xmm(3), true))
  let add = @decode.decode(b"\xc4\x41\x11\xfe\xcc", 0)
  assert_eq(add.op, Vex(Integer(Add), Xmm(9), 13, Xmm(12), false))
  assert_eq(add.bits, 32)
  let load = @decode.decode(b"\x65\xc4\x01\x7e\x6f\x4c\xac\xfc", 0)
  let addr : @decode.Address = {
    base: 12,
    index: 13,
    shift: 2,
    displacement: -4,
    address_bits: 64,
    segment: GS,
  }
  assert_eq(load.op, Vex(Copy(false), Xmm(9), 0, Mem(addr), true))
  assert_eq(load.len, 8)
  assert_eq(@decode.decode(b"\xc5\xf8\x77", 0).op, Vzero(false))
  assert_eq(@decode.decode(b"\xc5\xfc\x77", 0).op, Vzero(true))
  assert_eq(failure(b"\xc5\xf0\x77"), Some(Invalid))
  assert_eq(failure(b"\xc5\xf6\x6f\xc1"), Some(Invalid))
  assert_eq(failure(b"\x66\xc5\xf8\x77"), Some(Invalid))
  assert_eq(failure(b"\x45\xc5\xf8\x77"), Some(Invalid))
  assert_eq(failure(b"\xf0\xc5\xf8\x77"), Some(Invalid))
  assert_eq(failure(b"\xc4\x01\x7e\x6f\x4c\xac"), Some(Truncated))
  assert_eq(failure(b"\xc4\xe0\x7d\xef\xc0"), Some(Unsupported))
}

///|
test "REX is effective only immediately before the opcode" {
  let code = b"\x40\x88\xe0"
  assert_true(@decode.decode(code, 0).op == Move(Reg(0), Reg(4)))
  assert_true(@decode.decode(code, 1).op == Move(Reg(0), High(0)))
  assert_true(@decode.decode(code, 0, long_mode=false).op == Unary(Inc, Reg(0)))
  let ignored = @decode.decode(b"\x48\x66\x89\xc1", 0)
  assert_eq(ignored.bits, 16)
  assert_eq(@decode.decode(b"\x66\x48\x89\xc1", 0).bits, 64)
  assert_true(@decode.decode(b"\x4d\x41\x89\xc1", 0).op == Move(Reg(9), Reg(0)))
}

///|
test "operand overrides preserve full near targets in long mode" {
  let call = @decode.decode(b"\x66\xff\xd1", 0)
  assert_eq(call.op, Indirect(Reg(1), true))
  assert_eq(call.bits, 64)
  let jump = @decode.decode(b"\x66\x41\xff\xe2", 0)
  assert_eq(jump.op, Indirect(Reg(10), false))
  assert_eq(jump.bits, 64)
  assert_eq(@decode.decode(b"\x66\xff\x10", 0).bits, 64)
  assert_eq(@decode.decode(b"\x66\xff\x30", 0).bits, 16)
  assert_eq(@decode.decode(b"\xff\xd1", 0, long_mode=false).bits, 32)
}

///|
test "RIP relative, no base, extended index, negative disp8" {
  let rip = @decode.decode(b"\x4c\x8d\x05\xfc\xff\xff\xff", 0)
  let addr : @decode.Address = {
    base: 16,
    index: -1,
    shift: 0,
    displacement: -4,
    address_bits: 64,
    segment: Flat,
  }
  assert_true(rip.op == Lea(Reg(8), addr))
  let abs = @decode.decode(b"\x48\x8d\x04\x25\xfc\xff\xff\xff", 0)
  assert_true(abs.op == Lea(Reg(0), { ..addr, base: -1, }))
  let scaled = @decode.decode(b"\x65\x4b\x8b\x44\xa5\xfc", 0)
  assert_true(
    scaled.op ==
    Move(Reg(0), Mem({ ..addr, base: 13, index: 12, shift: 2, segment: GS, })),
  )
  let word = @decode.decode(b"\x67\x8b\x42\xfc", 0, long_mode=false)
  assert_true(
    word.op ==
    Move(
      Reg(0),
      Mem({ ..addr, base: 5, index: 6, address_bits: 16, segment: SS, }),
    ),
  )
}

///|
test "all truncations, including trailing SIB and immediates" {
  let cases : Array[Bytes] = [
    b"\x48\xb8\xfe\xff\xff\xff\xff\xff\xff\xff", b"\x48\x81\x84\x24\x00\x00\x00\x10\xff\xff\xff\xff",
    b"\x66\x0f\x7f\x44\x24\x08", b"\x0f\x84\x01\x02\x03\x04", b"\x64\x67\x8b\x05\x01\x02\x03\x04",
    b"\x0f\x1f\x84\x00\x00\x00\x00\x00", b"\x66\x66\x66\x66\x66\x66\x66\x66\x66\x66\x66\x66\x66\x66\x90",
  ]
  for bytes in cases {
    assert_eq(@decode.decode(bytes, 0).len, bytes.length())
    for i in 0..<bytes.length() {
      let prefix = bytes[:i].to_owned()
      assert_true(failure(prefix) is Some(Truncated))
    }
  }
  let overlong = b"\x66\x66\x66\x66\x66\x66\x66\x66\x66\x66\x66\x66\x66\x66\x66\x90"
  assert_true(failure(overlong) is Some(TooLong))
  // MOV r64,imm64 can run out of input and instruction bytes at
  // different points. Even an unaligned offset can use all 15 bytes.
  let wide = b"\xcc\x48\x48\x48\x48\x48\x48\x48\xb8\x01\x02\x03\x04\x05\x06\x07\x88"
  let valid = @decode.decode(wide, 2)
  assert_eq(valid.len, 15)
  assert_true(valid.op == Move(Reg(0), Imm(0x8807060504030201UL)))
  for size in 8..<=16 {
    let result = failure(wide[1:1 + size].to_owned())
    if size < 15 {
      assert_true(result is Some(Truncated))
    } else {
      assert_true(result is Some(TooLong))
    }
  }
  assert_true(@decode.decode(b"\xf0\x01\x10", 0).locked)
  assert_true(@decode.decode(b"\x48\x87\x08", 0).locked)
  assert_false(@decode.decode(b"\x48\x87\xc8", 0).locked)
  assert_true(failure(b"\xf0\x01\xd0") is Some(Invalid))
  assert_true(failure(b"\xf0\x39\x10") is Some(Invalid))
  assert_true(failure(b"\xf0\x8b\x10") is Some(Invalid))
  assert_true(failure(b"\x8d\xc0") is Some(Invalid))
}

///|
test "stack widths, immediate extension and SIMD prefixes" {
  assert_eq(@decode.decode(b"\x41\xff\xd0", 0).bits, 64)
  assert_eq(@decode.decode(b"\xff\xd0", 0, long_mode=false).bits, 32)
  assert_true(
    @decode.decode(b"\x48\x83\xc0\xff", 0).op ==
    Binary(Add, Reg(0), Imm(0xffffffffffffffffUL)),
  )
  assert_true(
    @decode.decode(b"\x66\x48\x0f\x7e\xc8", 0).op == Move(Reg(0), Xmm(1)),
  )
  assert_true(
    @decode.decode(b"\xf3\x45\x0f\x6f\xc1", 0).op ==
    VectorMove(Xmm(8), Xmm(9), false),
  )
}

///|
test "redundant repeat prefixes preserve legacy operations and count toward length" {
  for long_mode in [true, false] {
    for
      code in [
        b"\xf2\x73\x17", b"\xf2\x0f\x8d\xf9\xff\xff\xff", b"\xf2\xe8\x00\x00\x00\x00",
        b"\xf2\xe9\x01\x00\x00\x00", b"\xf2\xff\xd3", b"\xf2\xff\x20", b"\xf2\xc3",
        b"\xf2\xc2\x20\x00", b"\xf2\xff\xc0", b"\xf3\x83\xc2\x01", b"\xf3\xc3",
      ] {
      let bnd = @decode.decode(code, 0, long_mode~)
      let ordinary = @decode.decode(code, 1, long_mode~)
      assert_eq(bnd.len, ordinary.len + 1)
      assert_true(bnd.op == ordinary.op)
      assert_eq(bnd.bits, ordinary.bits)
    }
  }
  assert_true(failure(b"\xf2\xf0\xff\xc0") is Some(Invalid))
  assert_true(failure(b"\xf2\x0f\x85\x00") is Some(Truncated))
}

///|
fn failure(bytes : Bytes) -> @decode.DecodeError? {
  try {
    ignore(@decode.decode(bytes, 0))
    None
  } catch {
    e => Some(e)
  }
}
