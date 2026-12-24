// SPDX-License-Identifier: MIT

///|
test "cold blocks retain no graph and a promoted entry skips decoding" {
  let (cpu, image) = setup(b"\x48\xff\xc0\xeb\xfb")
  let visits = Map([])
  assert_eq(cpu.run(image, 2UL, visits=Some(visits), threshold=2), 2UL)
  assert_eq(image.cached(), 0)
  assert_eq(cpu.run(image, 2UL, visits=Some(visits), threshold=2), 2UL)
  assert_eq(image.cached(), 2)
  image.discard(image.base)
  assert_eq(cpu.run(image, 2UL, visits=Some(visits), threshold=2), 0UL)
  assert_true(cpu.stop == Promote)
  assert_eq(image.cached(), 1)
  assert_eq(cpu.read(0), 2UL)
}

///|
test "overlapping entries keep independent counters up to promotion" {
  // 48 90 and 90 both decode as NOPs and end at the same address.
  let (cpu, image) = setup(b"\x48\x90\x90")
  let visits = Map([])
  let a = image.base
  let b = a + 1UL
  for pc in [a, b, a, a] {
    cpu.write(@ir.PC, pc)
    assert_eq(cpu.run(image, 1UL, visits=Some(visits), threshold=3), 1UL)
    assert_eq(cpu.read(@ir.PC), a + 2UL)
  }
  let first = visits[a]
  cpu.write(@ir.PC, a)
  assert_eq(cpu.run(image, 1UL, visits=Some(visits), threshold=3), 0UL)
  assert_true(cpu.stop == Promote)
  assert_eq(first.val, 3)
  assert_eq(visits[b].val, 1)
  assert_eq(cpu.run(image, 1UL, visits=Some(visits), threshold=4), 1UL)
  assert_eq(first.val, 4)
  let packed = FixedArray::make(64, 0UL)
  packed[0] = 4UL
  assert_eq(
    cpu.run(image, 1UL, visits=Some(visits), threshold=4, packed=Some(packed)),
    0UL,
  )
  assert_true(cpu.stop == Promote)
  assert_eq(visits.length(), 2)
}
