// SPDX-License-Identifier: MIT

///|
fn setup(bytes : Bytes) -> (@interpreter.Cpu, @ir.Image) {
  let cpu = @interpreter.Cpu::new(0x400000000UL, 64)
  let code = @ir.Image::new(bytes, 0x140001000UL)
  cpu.write(@ir.PC, code.base)
  cpu.write(@ir.SP, cpu.data_base + 56UL)
  (cpu, code)
}

///|
test "a loop resumes at every instruction and respects the guest return" {
  let (cpu, image) = setup(
    b"\x31\xc0\xb9\x04\x00\x00\x00\x48\x01\xc8\xff\xc9\x75\xf9\xc3",
  )
  assert_eq(cpu.run(image, 0UL), 0UL)
  for _ in 0..<14 {
    assert_eq(cpu.run(image, 1UL), 1UL)
    assert_true(cpu.stop == Budget)
  }
  assert_eq(cpu.read(0), 10UL)
  assert_eq(cpu.read(1), 0UL)
  assert_eq(cpu.flags(), 0x246UL)
  assert_eq(cpu.run(image, 2UL), 1UL)
  assert_true(cpu.stop == Outside)
  assert_eq(cpu.read(@ir.PC), 0UL)
  assert_eq(cpu.read(@ir.SP), cpu.data_base + 64UL)
}

///|
test "cold step storage never escapes into a cached graph or another page" {
  let (cpu, image) = setup(b"\x50\x59\x48\xff\xc1\x90")
  let visits = Map([])
  for attempt in 0..<2 {
    cpu.write(@ir.PC, image.base)
    cpu.write(0, 100UL)
    assert_eq(cpu.run(image, 4UL, visits=Some(visits), threshold=3), 4UL)
    assert_eq(cpu.read(1), 101UL)
    assert_eq(cpu.read(@ir.SP), cpu.data_base + 56UL)
    assert_eq(image.cached(), attempt * 4)
  }
  let other = @ir.Image::new(b"\x31\xc9\x90", image.base)
  cpu.write(@ir.PC, image.base)
  assert_eq(cpu.run(other, 2UL, visits=Some(Map([])), threshold=3), 2UL)
  assert_eq(cpu.read(1), 0UL)
  cpu.write(@ir.PC, image.base)
  cpu.write(0, 500UL)
  assert_eq(cpu.run(image, 4UL, visits=Some(Map([])), threshold=3), 4UL)
  assert_eq(cpu.read(1), 501UL)
  assert_eq(image.cached(), 4)
}

///|
test "XCHG aliases, 16-bit writes and 32-bit zero extension" {
  let (cpu, image) = setup(b"\x86\xe0\x66\xb8\x11\x22\x89\xc0")
  cpu.write(0, 0xfedcba9876543210UL)
  for expected in [0xfedcba9876541032UL, 0xfedcba9876542211UL, 0x76542211UL] {
    assert_eq(cpu.run(image, 1UL), 1UL)
    assert_eq(cpu.read(0), expected)
  }
}

///|
test "CALL observes old RSP and a failed push cannot change it" {
  let (cpu, image) = setup(b"\xff\xd4")
  let sp = cpu.read(@ir.SP)
  cpu.write(@ir.SP, cpu.data_base + 4UL)
  assert_eq(cpu.run(image, 2UL), 0UL)
  assert_true(cpu.stop is WriteFault(_))
  assert_eq(cpu.read(@ir.SP), cpu.data_base + 4UL)
  assert_eq(cpu.read(@ir.PC), image.base)
  cpu.write(@ir.SP, sp)
  assert_eq(cpu.run(image, 2UL), 1UL)
  assert_eq(cpu.read(@ir.PC), sp)
  assert_eq(cpu.read(@ir.SP), sp - 8UL)
  assert_eq(cpu.data[48].to_int(), 2)
  assert_eq(cpu.data[52].to_int(), 1)
}

///|
test "unaligned MOVDQA faults and a split MOVDQU store cannot partially commit" {
  let (cpu, aligned) = setup(b"\x66\x0f\x7f\x04\x24")
  cpu.write(@ir.XMM, 0xfedcba9876543210UL)
  assert_eq(cpu.run(aligned, 1UL), 0UL)
  assert_true(cpu.stop is Unaligned(_))
  let unaligned = @ir.Image::new(b"\xf3\x0f\x7f\x04\x24", aligned.base)
  assert_eq(cpu.run(unaligned, 1UL), 0UL)
  assert_true(cpu.stop is WriteFault(_))
  assert_eq(cpu.data[56].to_int(), 0)
  assert_eq(cpu.read(@ir.PC), aligned.base)
}

///|
test "CMOV reads even when false and unsupported instructions preserve PC" {
  let (cpu, image) = setup(b"\x0f\x44\x03\x0f\x32")
  cpu.write(0, 0xaaaaaaaa12345678UL)
  assert_eq(cpu.run(image, 9UL), 0UL)
  assert_true(cpu.stop == ReadFault(0UL))
  cpu.write(3, cpu.data_base)
  assert_eq(cpu.run(image, 9UL), 1UL)
  assert_true(cpu.stop == Decode(Unsupported))
  assert_eq(cpu.read(@ir.PC), image.base + 3UL)
  assert_eq(cpu.read(0), 0x12345678UL)
}
