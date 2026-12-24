// SPDX-License-Identifier: MIT

///|
test "each overlapping start retains its own step across cache groups" {
  let code : Array[Byte] = Array::make(257, 0x90)
  code[127] = 0xb8 // mov eax, 90909090h
  let image = @ir.Image::new(Bytes::from_array(code[:]), 0x1000UL)
  let scratch = Some(@ir.StepBuffer::new())
  assert_eq(image.step(0x107fUL, retain=false, scratch~).next, 0x1084UL)
  assert_eq(image.cached(), 0)
  for _ in 0..<2 {
    assert_eq(image.step(0x107fUL).next, 0x1084UL)
    assert_eq(image.step(0x1080UL).next, 0x1081UL)
    assert_eq(image.step(0x1100UL).next, 0x1101UL)
    assert_eq(image.cached(), 3)
    image.discard(0x107fUL)
    image.discard(0x107fUL)
    image.discard(0x0fffUL)
    image.discard(0x1101UL)
    assert_eq(image.cached(), 2)
    assert_eq(image.step(0x1080UL).next, 0x1081UL)
    image.clear_steps()
    assert_eq(image.cached(), 0)
  }
  ignore(image.step(0x1080UL))
  image.discard(0x1080UL)
  assert_eq(image.cached(), 0)
}

///|
test "cached fetch compares full addresses before using byte offsets" {
  let base = 0xfffffffffffffffeUL
  let image = @ir.Image::new(b"\x90\x90\x90", base)
  assert_true(image.known(base) is None)
  let ins = image.fetch(base, true)
  assert_true(ins is Decoded(_))
  assert_true(image.known(base) is Some(Decoded(_)))
  assert_true(image.known(0xfffffffeUL) is None)
  assert_true(image.known(0UL) is None)
  ignore(image.step(base))
  assert_true(image.known(base) is Some(Lifted(_)))
  image.discard(base)
  assert_true(image.known(base) is None)
}

///|
test "prepared and decoded branches update one history per instruction and snapshot" {
  let image = @ir.Image::new(b"\xc3\xc3", 0x140001000UL)
  let pc = image.base
  assert_true(image.history(pc) is None)
  image.observe_indirect(pc, 10UL)
  let cell = image.history(pc).unwrap()
  assert_eq(image.destinations(pc), Some((10UL, 10UL)))
  cell.observe(11UL)
  cell.observe(11UL)
  assert_eq(image.destinations(pc), Some((11UL, 10UL)))
  image.observe_indirect(pc + 1UL, 15UL)
  image.observe_indirect(pc, 12UL)
  cell.observe(11UL)
  assert_eq(image.destinations(pc), Some((11UL, 12UL)))
  assert_eq(image.destinations(pc + 1UL), Some((15UL, 15UL)))
  let replacement = @ir.Image::new(image.code, pc)
  assert_true(replacement.destinations(pc) is None)
}
