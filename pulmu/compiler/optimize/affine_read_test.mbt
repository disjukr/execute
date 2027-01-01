// SPDX-License-Identifier: MIT

///|
test "an affine prefix shares the header check but keeps ordered reads" {
  fn plan(bytes : Bytes) -> @optimize.AffineLoop? {
    let image = @ir.Image::new(bytes, 0UL)
    @optimize.affine_loop(image, @cfg.discover(image, [0UL])[0])
  }
  // ADD EAX,[RBX] / XOR EAX,[RBX] / INC ECX / CMP ECX,EDX / JB
  let p = plan(b"\x03\x03\x33\x03\xff\xc1\x39\xd1\x72\xf6\xcc").unwrap()
  assert_false(p.folded)
  let mut check = -1
  let mut loads = 0
  for i, n in p.step.nodes {
    match n {
      Check(_, 4, false, false) => {
        assert_eq(check, -1)
        check = @ir.SLOTS + i
      }
      Load(addr, 0, 4) => {
        assert_eq(addr, check)
        loads += 1
      }
      _ => ()
    }
  }
  assert_true(check >= @ir.SLOTS)
  assert_eq(loads, p.factor * 2)
  // A late fault, a changing address, a second translation and a
  // data-dependent induction test each require the scalar path.
  for
    bytes in [
      b"\xff\xc1\x03\x03\x39\xd1\x72\xf8\xcc", b"\x03\x03\xff\xc3\xff\xc1\x39\xd1\x72\xf6\xcc",
      b"\x03\x03\x33\x06\xff\xc1\x39\xd1\x72\xf6\xcc", b"\x03\x0b\x39\xd1\x72\xfa\xcc",
    ] {
    assert_true(plan(bytes) is None)
  }
}
