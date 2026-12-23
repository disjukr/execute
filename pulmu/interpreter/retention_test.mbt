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
