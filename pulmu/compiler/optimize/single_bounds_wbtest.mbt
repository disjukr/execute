// SPDX-License-Identifier: MIT

///|
test "single bounds track magnitude and grid through the actual x87 use graph" {
  for wide in [false, true] {
    fn checks(code : Bytes) -> FixedArray[SingleCheck] raise {
      let block = ssa_block(0UL, code, [], long_mode=wide)
      let parts = optimize(block.steps, split_stores=true)
      let (end, plan) = single_x87(block.steps, parts, 0, grouping=FixedCells).unwrap()
      assert_eq(end, parts.length())
      plan.normal_checks().unwrap()
    }

    fn range(check : SingleCheck) -> (UInt64, UInt64) {
      guard check is InputRange(low, width) else {
        abort("missing input range")
      }
      (low, low + width)
    }

    // A product observed directly is normal down to 2^-63 * 2^-63.
    // The inputs have room for a total exponent of 127.
    let product = checks(b"\xd9\x03\xd8\x4b\x04")
    assert_eq(range(product[0]), (0x20000000UL, 0x5f000000UL))
    assert_eq(range(product[1]), (0x20000000UL, 0x5f800000UL))
    assert_true(product[2] is ProvenNormal)
    // Subtraction may cancel all but the bottom bit. Reserve another
    // 23 bits of the rounded product and one upper bit for addition.
    let diff = checks(b"\xd9\x03\xd8\x4b\x04\xd8\x63\x08")
    assert_eq(range(diff[0]), (0x26000000UL, 0x5f000000UL))
    assert_eq(range(diff[1]), (0x25800000UL, 0x5f000000UL))
    assert_eq(range(diff[3]), (0x0c000000UL, 0x7e800000UL))
    assert_true(diff[4] is ProvenNormal)
    // The same value appears on both sides of x*x and as an addend.
    let square = checks(b"\xd9\x03\xd9\xc0\xd8\xc9\xde\xc1")
    assert_eq(range(square[0]), (0x26000000UL, 0x5f000000UL))
    assert_true(square[2] is ProvenNormal)
    // A checked quotient does not prove a subsequent square. Preserve
    // the original result check and the reversed divisor's zero test.
    let divide = checks(b"\xd9\x03\xd8\x7b\x04\xd8\xc8")
    assert_true(divide[2] is NonzeroDivisor(0))
    assert_true(divide[3] is OriginalCheck)
    let root = checks(b"\xd9\x03\xd9\xfa")
    assert_true(root[0] is OriginalCheck)
    assert_true(root[1] is NonnegativeRoot(0))
  }
}
