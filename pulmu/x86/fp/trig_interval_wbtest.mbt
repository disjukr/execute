// SPDX-License-Identifier: MIT

///|
test "trig reduction constants and the accepted quadrant enclose the full series" {
  let half = trig_half_pi
  let fixed = half >> (FRACTION - 192)
  assert_eq((fixed >> 192).to_uint64(), 1UL)
  assert_eq((fixed >> 128).to_uint64(), 0x921fb54442d18469UL)
  assert_eq((fixed >> 64).to_uint64(), 0x8000000000000000UL)
  assert_eq(fixed.to_uint64(), 0UL)
  let quarter = half >> 1
  assert_eq((quarter >> (FRACTION - 64)).to_uint64(), 0xc90fdaa22168c234UL)
  assert_eq(((1N << (FRACTION + 64)) / half).to_uint64(), 0xa2f9836e4e44152aUL)
  fn check(
    hi : UInt64,
    lo : UInt64,
    n : @bigint.BigInt,
    limit : Int32,
  ) -> Unit raise {
    let v = (@bigint.BigInt::from_uint64(hi) << 64) +
      @bigint.BigInt::from_uint64(lo)
    let delta = n - (v << (FRACTION - 128))
    let radius = @bigint.BigInt::from_int(limit) << (FRACTION - 128)
    assert_true(delta > -radius && delta < radius)
  }
  let mut checked = 0
  let mut state = 0x285f04b5419a47UL
  for e = -46; e < 63; e = e + 1 {
    state = state * 6364136223846793005UL + 1UL
    for sig in [TOP, TOP | state, 0xffffffffffffffffUL, 0xc90fdaa22168c235UL] {
      if reduce_angle(sig, e) is Some(t) {
        let z = @bigint.BigInt::from_uint64(sig) << (FRACTION - 63 + e)
        let q = (z + quarter) / half
        assert_eq(t.quadrant, q.to_uint64().to_int() & 3)
        let base = q * half
        assert_eq(t.below, z < base)
        let r = if z < base { base - z } else { z - base }
        let exact = (@bigint.BigInt::from_uint64(t.hi) << 64) +
          @bigint.BigInt::from_uint64(t.lo)
        assert_eq(exact << (FRACTION - 128), r)
        let (sine, cosine) = sincos(r)
        let s = angle_series(t, false)
        let c = angle_series(t, true)
        check(s.hi, s.lo, sine, 192)
        check(c.hi, c.lo, cosine, 192)
        checked += 1
      }
    }
  }
  assert_true(checked > 400)
}

///|
test "FSIN and FCOS preserve the last bit, C1 and exception status" {
  for op in [SIN, COS] {
    for ctrl in [0UL, 0x7fUL, 0x27fUL, 0x77fUL, 0xa7fUL, 0xf7fUL] {
      for
        (sig, se) in [
          (TOP, 16383UL),
          (0xfe00000000000000UL, 16383UL + 17UL),
          (TOP + 3UL, 16383UL - 25UL),
          (0xc90fdaa22168c235UL, 16383UL),
          (0xffffffffffffffffUL, 16383UL + 62UL),
        ] {
        for sign in [0UL, 32768UL] {
          let xh = se | sign
          let (lo, hi, route) = x87_trig(op, sig, xh, sig, xh, ctrl)
          assert_eq(route, 4)
          let expected = precise(op, sig, xh, sig, xh, ctrl)
          assert_eq((lo, hi), (expected.lo, expected.hi))
        }
      }
    }
    let (lo, _) = angle_result(op, TOP, 16383UL, 0x37fUL)
    assert_true(lo != 0UL)
    for
      (sig, se) in [
        (0UL, 0UL),
        (0UL, 32768UL),
        (TOP - 1UL, 0UL),
        (0x8000000000000001UL, 32767UL),
        (TOP, 32767UL),
        (TOP, 16383UL + 63UL),
        (TOP, 16383UL - 47UL),
        (0xc90fdaa22168c235UL, 16383UL),
      ] {
      assert_eq(angle_result(op, sig, se, 0x37fUL), (0UL, 0UL))
      assert_eq(
        x87_trig(op, sig, se, sig, se, 0x37fUL),
        x87(op, sig, se, sig, se, 0x37fUL),
      )
    }
    assert_eq(
      x87_trig(op, TOP, 16383UL, TOP, 32767UL, 0UL),
      x87(op, TOP, 16383UL, TOP, 32767UL, 0UL),
    )
  }
}
