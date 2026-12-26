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
test "short encodings share only the instruction across snapshots and addresses" {
  let cache = Some(@ir.DecodeCache::new())
  let a = @ir.Image::new(b"\xeb\x04\x90\x90", 0x4000UL)
  let b = @ir.Image::new(a.code, 0x100004000UL)
  let x = a.fetch(a.base, true, cache~)
  let y = b.fetch(b.base, true, cache~)
  assert_true(physical_equal(x, y))
  assert_true(a.step(a.base).nodes[0] is CodeAddress(0x4006UL))
  assert_true(b.step(b.base).nodes[0] is CodeAddress(0x100004006UL))
  // A different instruction in the same two-byte slot (53).
  let collision = @ir.Image::new(b"\x89\x02\x90\x90", a.base, decoder=cache)
  assert_false(physical_equal(collision.fetch(a.base, false), x))
  // A changed displacement at the same address still needs a new decode.
  let c = @ir.Image::new(b"\xeb\x02\x93\x90", a.base)
  ignore(c.fetch(c.base, true, cache~))
  assert_true(c.step(c.base).nodes[0] is CodeAddress(0x4004UL))
  let end = @ir.Image::new(b"\xeb", a.base)
  let failure = Ok(end.fetch(end.base, true, cache~)) catch { e => Err(e) }
  assert_true(failure is Err(Truncated))
  assert_eq(end.cached(), 0)
  let d = @ir.Image::new(b"\x48\x90\x90\x90", a.base)
  let e = @ir.Image::new(d.code, d.base, long_mode=false)
  assert_true(d.fetch(d.base, false, cache~) is Decoded({ len: 2, .. }))
  assert_true(e.fetch(e.base, false, cache~) is Decoded({ len: 1, .. }))
  for byte in [1, 2] {
    // Same four-byte prefix, but the instruction needs a fifth byte.
    let imm = if byte == 1 {
      b"\xb8\x00\x00\x00\x01"
    } else {
      b"\xb8\x00\x00\x00\x02"
    }
    let image = @ir.Image::new(imm, a.base)
    assert_true(
      image.fetch(a.base, false, cache~) is Decoded({ op: Move(_, Imm(n)), .. }) &&
      n == byte.to_uint64() << 24,
    )
  }
}

///|
test "reusing a short instruction ignores exactly the following instruction" {
  let decoder = Some(@ir.DecodeCache::new())
  for
    (a, b) in [
      (b"\xc3\x00\x00\x00", b"\xc3\xff\xff\xff"),
      (b"\x75\x18\x00\x00", b"\x75\x18\x55\x77"),
      (b"\x48\x89\xc8\x00", b"\x48\x89\xc8\xcc"),
    ] {
    let first = @ir.Image::new(a, 0UL, decoder~)
    let other = @ir.Image::new(b, 8192UL, decoder~)
    assert_true(
      physical_equal(first.fetch(0UL, true), other.fetch(8192UL, true)),
    )
  }
  let a = @ir.Image::new(b"\x48\x83\xc0\x01", 0UL, decoder~)
  let b = @ir.Image::new(b"\x48\x83\xc0\x02", 0UL, decoder~)
  guard a.fetch(0UL, true) is Decoded(first) else { fail("first") }
  guard b.fetch(0UL, true) is Decoded(second) else { fail("second") }
  assert_false(first == second)
}

///|
test "vary the suffix of every two-byte prefix in a shared decoder" {
  let decoder = Some(@ir.DecodeCache::new())
  let bytes : Array[Byte] = Array::make(16, 0)
  for prefix in 0..<65536 {
    bytes[0] = (prefix >> 8).to_byte()
    bytes[1] = (prefix & 255).to_byte()
    for suffix in [0, 255] {
      bytes[2] = suffix.to_byte()
      bytes[3] = (255 - suffix).to_byte()
      let image = @ir.Image::new(Bytes::from_array(bytes[:]), 0UL, decoder~)
      let direct = Ok(@x86.decode(image.code, 0)) catch { e => Err(e) }
      let cached = Ok(image.fetch(0UL, false)) catch { e => Err(e) }
      match (direct, cached) {
        (Ok(a), Ok(Decoded(b))) => assert_true(a == b)
        (Err(a), Err(b)) => assert_true(a == b)
        _ => fail("different decoding for prefix \{prefix}")
      }
    }
  }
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

///|
test "indirect bias ages, keeps a rare fallback and survives ordered worker replay" {
  let image = @ir.Image::new(b"\xff\xe3", 0UL)
  image.observe_indirect(0UL, 9UL)
  let site = image.history(0UL).unwrap()
  for _ in 0..<300 {
    site.observe(9UL)
  }
  assert_eq(site.bias(0UL), (256, 256))
  assert_eq(site.bias(4096UL), (0, 256))
  site.observe(17UL)
  assert_eq(site.bias(0UL), (128, 129))
  assert_eq(image.destinations(0UL), Some((9UL, 17UL)))
  site.observe(19UL)
  assert_eq(image.destinations(0UL), Some((9UL, 19UL)))
  for _ in 0..<260 {
    site.observe(19UL)
  }
  assert_eq(image.destinations(0UL), Some((19UL, 9UL)))
  let copy = @ir.Image::new(image.code, 0UL)
  image.each_indirect(fn(off, dst) {
    copy.observe_indirect(off.to_uint64(), dst)
  })
  assert_eq(copy.destinations(0UL), image.destinations(0UL))
}
