// SPDX-License-Identifier: MIT

///|
fn float_test_loop(
  bytes : Bytes,
  reject~ : Int32 = 0,
  observe~ : Bool = true,
) -> BranchTrip? {
  let length = bytes.length() + 3
  // DEC ECX, JNZ to the start of the trip.
  let code = bytes + b"\x49\x75" + Bytes::make(1, (256 - length).to_byte())
  let block = ssa_block(0UL, code, [0UL, length.to_uint64()])
  float_trip32(block, 2, observe, Some(Map([(0UL, reject)])))
}

///|
test "PE32 floating trips require an isolated stack, a closed branch and normal results" {
  let mul = b"\xd9\x03\xd8\x4b\x04"
  let plus = b"\xd9\x06\xd8\x4e\x04\xde\xc1"
  let pop = b"\xd9\x1f"
  let body = mul + plus + pop
  let ok = float_test_loop(body).unwrap()
  let fp = ok.floats.unwrap()
  assert_eq(ok.budget, 8)
  assert_true(ok.fixed is Some([(2, 0x200000001UL)]))
  assert_true(float_test_loop(body, observe=false).unwrap().fixed is Some([]))
  assert_eq(fp.images, 0x0101000000000000UL)
  assert_eq(fp.limits, (0x2b800000UL, 0x28000000UL))
  assert_eq(ok.step.stores.length(), 1)
  assert_true(float_test_loop(body, reject=@ir.X87_REJECTED) is None)
  assert_true(float_test_loop(body, reject=@ir.X87_WIDE) is None)
  // An extra push, a status observer, division, a product whose
  // exponent cannot be bounded, and a 64-bit memory operand.
  assert_true(float_test_loop(mul + body) is None)
  assert_true(float_test_loop(mul + b"\xdf\xe0" + plus + pop) is None)
  assert_true(float_test_loop(mul + b"\xd8\x73\x08" + plus + pop) is None)
  assert_true(float_test_loop(mul + b"\xd8\x4b\x08" + plus + pop) is None)
  assert_true(float_test_loop(b"\xdd\x03\xd8\x4b\x04" + plus + pop) is None)
  // Incoming carry could require a deferred flag program.
  assert_true(float_test_loop(b"\x11\xd0" + body) is None)
}
