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

///|
test "PE32 x87 probes cover signed field offsets and only disjoint reads skip hazards" {
  // Read EBX+8, +4, +0 and -4. Write EDI+0 and +4, then read
  // one word at +8 (disjoint) or +7 (one byte of overlap).
  let first = b"\xd9\x43\x08\xd8\x4b\x04\xd9\x1f"
  let second = b"\xd9\x03\xd8\x4b\xfc\xd9\x5f\x04"
  for offset in [7, 8] {
    let last = b"\xd9\x47" +
      Bytes::make(1, offset.to_byte()) +
      b"\xd8\x4b\x08\xd9\x5f\x10"
    let plan = float_test_loop(first + second + last).unwrap()
    let mem = plan.updates.unwrap()
    let mut loads = 0
    for node in plan.step.nodes {
      if node is Load(ptr, 0, 4) {
        let probe = mem.probes[ptr]
        if loads == 0 {
          assert_eq(probe.low, -12)
          assert_eq(probe.high, 4)
        }
        if loads == 4 {
          assert_eq(probe.anchor, plan.step.stores[0].address)
          assert_eq(probe.delta, offset)
          if offset == 8 {
            assert_true(mem.reads[ptr].hazards.is_empty())
          } else {
            assert_true(mem.reads[ptr].hazards is [{ bytes: 4, .. }])
            assert_eq(
              mem.reads[ptr].hazards[0].address,
              plan.step.stores[1].address,
            )
          }
        }
        if loads == 5 {
          assert_true(mem.reads[ptr].hazards is [{ bytes: 8, .. }])
        }
        loads += 1
      }
    }
    assert_eq(loads, 6)
  }
}

///|
test "PE32 floating trips forward a proven word and guard partial aliases" {
  let first = b"\xd9\x03\xd8\x4b\x04\xd9\x1f"
  for d in [0, 1] {
    let second = b"\xd9\x47" +
      Bytes::make(1, d.to_byte()) +
      b"\xd8\x4b\x08\xd9\x5f\x04"
    let plan = float_test_loop(first + second).unwrap()
    let mem = plan.updates.unwrap()
    let mut loads = 0
    for node in plan.step.nodes {
      if node is Load(ptr, 0, 4) {
        if loads == 2 {
          let read = mem.reads[ptr]
          if d == 0 {
            assert_eq(read.forwarded, Some(plan.step.stores[0].value))
            assert_true(read.hazards.is_empty())
          } else {
            assert_true(read.forwarded is None)
            assert_true(read.hazards is [{ bytes: 4, .. }])
          }
        }
        loads += 1
      }
    }
    assert_eq(loads, 4)
  }
}
