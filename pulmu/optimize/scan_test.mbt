// SPDX-License-Identifier: MIT

///|
test "only a nonzero unit-stride scan with no other live effects can widen" {
  fn classify(code : Bytes) -> @optimize.Scan? {
    let fragments = @optimize.optimize(sequence(code))
    if fragments.length() != 1 {
      return None
    }
    @optimize.scan(fragments[0].step)
  }
  // Byte and word scans, respectively using an index and a pointer.
  assert_true(
    classify(b"\x80\x7c\x01\x01\x00\x48\x8d\x40\x01\x75\xf5")
    is Some({ index: 0, width: 1, .. }),
  )
  assert_true(
    classify(b"\x66\x83\x39\x00\x48\x8d\x49\x02\x75\xf6")
    is Some({ index: 1, width: 2, .. }),
  )
  assert_true(classify(b"\x80\x39\x00\x48\x8d\x49\x02\x75\xf7") is None)
  assert_true(classify(b"\x80\x39\x01\x48\x8d\x49\x01\x75\xf7") is None)
  assert_true(classify(b"\x80\x39\x00\x48\x8d\x49\x01\x74\xf7") is None)
  assert_true(classify(b"\x80\x39\x00\x48\x8d\x49\x01\x75\xf8") is None)
  assert_true(classify(b"\x80\x39\x00\x48\xff\xc1\x75\xf8") is None)
  assert_true(classify(b"\x80\x39\x00\x48\x8d\x49\x01\x89\xc3\x75\xf5") is None)
}

///|
test "baseline fragments retain the scan induction variable and zero test" {
  let blocks = @optimize.baseline(
    sequence(b"\x80\x7c\x01\x01\x00\x48\x8d\x40\x01\x75\xf5"),
  )
  assert_eq(blocks.length(), 1)
  assert_true(
    @optimize.scan(blocks[0].step) is Some({ index: 0, width: 1, .. }),
  )
  // TEST byte ptr [rcx],0x7f and CMP byte ptr [rcx],1 stop on other data.
  for
    code in [
      b"\xf6\x01\x7f\x48\x8d\x49\x01\x75\xf7", b"\x80\x39\x01\x48\x8d\x49\x01\x75\xf7",
    ] {
    let blocks = @optimize.baseline(sequence(code))
    assert_true(@optimize.scan(blocks[0].step) is None)
  }
}
