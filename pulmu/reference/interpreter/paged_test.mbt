// SPDX-License-Identifier: MIT

///|
test "a discontiguous store checks both pages before changing the first" {
  let cpu = @interpreter.Cpu::new(0UL, 12288, paged=true)
  let image = @ir.Image::new(b"\x48\x89\x03\x48\x8b\x0b", 0x1000UL)
  let base = 0x400000000UL
  cpu.write(@ir.PC, image.base)
  cpu.write(0, 0x8877665544332211UL)
  cpu.write(3, base + 4093UL)
  assert_true(cpu.map(base, 8192UL, 3))
  assert_true(cpu.map(base + 4096UL, 0UL, 1))
  assert_eq(cpu.run(image, 2UL), 0UL)
  assert_true(cpu.stop == WriteFault(base + 4096UL))
  assert_eq(cpu.data[12285].to_int(), 0)
  assert_true(cpu.map(base + 4096UL, 0UL, 3))
  assert_eq(cpu.run(image, 2UL), 2UL)
  assert_eq(cpu.data[12285].to_int(), 0x11)
  assert_eq(cpu.data[0].to_int(), 0x44)
  assert_eq(cpu.data[4].to_int(), 0x88)
  assert_eq(cpu.read(1), cpu.read(0))
}

///|
test "a store through a writable alias stops before the next instruction" {
  let cpu = @interpreter.Cpu::new(0UL, 4096, paged=true)
  let image = @ir.Image::new(b"\x88\x03\x90", 0x1000UL)
  assert_true(cpu.map(image.base, 0UL, 5))
  assert_true(cpu.map(0x5000UL, 0UL, 3))
  cpu.write(@ir.PC, image.base)
  cpu.write(3, 0x5002UL)
  cpu.write(0, 0xccUL)
  assert_eq(cpu.run(image, 2UL), 1UL)
  assert_true(cpu.stop == CodeChanged)
  assert_eq(cpu.read(@ir.PC), 0x1002UL)
  assert_eq(cpu.data[2].to_int(), 0xcc)
}
