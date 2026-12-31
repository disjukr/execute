// SPDX-License-Identifier: MIT

///|
test "fixed power constants and high product enclose the low terms" {
  let c = (1N << (FRACTION + 127)) / ln2
  assert_eq((c >> 64).to_uint64(), 0xb8aa3b295c17f0bbUL)
  assert_eq(c.to_uint64(), 0xbe87fed0691d3e88UL)
  let base = ln2 >> (FRACTION - 128)
  assert_eq((base >> 64).to_uint64(), 0xb17217f7d1cf79abUL)
  assert_eq(base.to_uint64(), 0xc9e3b39803f2f6afUL)
  fn pair(a : UInt64, b : UInt64) -> @bigint.BigInt {
    (@bigint.BigInt::from_uint64(a) << 64) + @bigint.BigInt::from_uint64(b)
  }
  let cases = [
    0UL,
    1UL,
    0xffffffffUL,
    TOP - 1UL,
    TOP,
    TOP + 1UL,
    0xffffffffffffffffUL,
  ]
  for a in cases {
    for b in cases {
      let n = pair(a, b)
      for div in [2UL, 3UL, 31UL, 64UL, 127UL, 128UL] {
        let { hi: h, lo: l, } = fraction_divide(a, b, div)
        assert_eq(pair(h, l), n / @bigint.BigInt::from_uint64(div))
      }
      for x in cases {
        for y in cases {
          let { hi, lo, } = fraction_product(a, b, x, y)
          let diff = ((n * pair(x, y)) >> 128) - pair(hi, lo)
          assert_true(diff >= 0N && diff < 3N)
        }
      }
    }
  }
}

///|
test "power intervals reject uncertain halfway, carry and cancellation" {
  let radius = 16384UL
  for delta in [0UL, 1UL, radius - 1UL, radius] {
    for tail in [delta, 0UL - delta, TOP + delta, TOP - delta] {
      assert_eq(fraction_round(0x7fUL, false, 0, TOP, tail), (0UL, 0UL))
    }
  }
  assert_eq(fraction_round(0x7fUL, false, 0, 1UL, TOP), (0UL, 0UL))
  assert_eq(fraction_round(0x7fUL, false, -16382, TOP, TOP >> 1), (0UL, 0UL))
  assert_eq(fraction_round(0x7fUL, false, 16384, TOP, TOP >> 1), (0UL, 0UL))
  for neg in [false, true] {
    for ctrl in [0x7fUL, 0x47fUL, 0x87fUL, 0xc7fUL] {
      for
        tail in [
          radius + 1UL,
          TOP - radius - 1UL,
          TOP + radius + 1UL,
          0UL - radius - 1UL,
        ] {
        let all = 0xffffffffffffffffUL
        let (sig, meta) = fraction_round(ctrl, neg, 0, all, tail)
        let { value: v, flags, } = rounded(
          { ..format(EXT, ctrl.to_int(), false), precision: 64, },
          neg,
          -1,
          all,
          tail,
        )
        let { lo: expected, hi: upper, } = extended(v)
        assert_eq((sig, meta), (expected, upper | (flags.to_uint64() << 16)))
      }
    }
  }
}

///|
test "live powers match the full series for every rounding direction" {
  fn check(
    op : Int32,
    a : UInt64,
    ah : UInt64,
    b : UInt64,
    bh : UInt64,
    ctrl : UInt64,
  ) -> Unit raise {
    let expected = x87(op, a, ah, b, bh, ctrl)
    assert_eq(x87_power(op, a, ah, b, bh, ctrl), expected)
  }
  let mut state = 30617UL
  fn next() -> UInt64 {
    state = state * 6364136223846793005UL + 1442695040888963407UL
    state | TOP
  }
  let mut logs = 0
  let mut powers = 0
  for i in 0..<2048 {
    let a = next()
    let b = next() & 0xfffffffffffffffeUL
    let sign = if (i & 4) == 0 { 0UL } else { 32768UL }
    let ctrl = ((i & 3) << 10).to_uint64() | ((a >> 5) & 0x37fUL)
    let ah = sign | (16383 + (a.to_int() & 63) - 32).to_uint64()
    let bh = (16383 + (b.to_int() & 127) - 65).to_uint64()
    let eh = sign | (16382 - ((b >> 32).to_int() & 15)).to_uint64()
    let { value: x, .. } = decode(EXT, a, ah, false)
    let { value: y, .. } = decode(EXT, b, bh, false)
    let { value: z, .. } = decode(EXT, a, eh, false)
    let (m, _) = binary_log_product(x, y, ctrl)
    let (n, _) = binary_exp2m1(z, ctrl)
    logs += (m != 0UL).to_int()
    powers += (n != 0UL).to_int()
    check(LOG, a, ah, b, bh, ctrl)
    check(EXP2M1, a, eh, a, eh, ctrl)
  }
  assert_true(logs > 2000 && powers > 2000)
  // Include limits with cancellation, non-normal encodings, odd
  // significands, exact powers of two, and wrapped exponent traps.
  for ctrl in [0UL, 0x27fUL, 0x77fUL, 0xb7fUL, 0xf7fUL] {
    for
      sig in [
        TOP - 1UL,
        TOP,
        TOP + 1UL,
        TOP + 2UL,
        0xfffffffffffffffeUL,
        0xffffffffffffffffUL,
      ] {
      for se in [0UL, 1UL, 16337UL, 16382UL, 16383UL, 16384UL, 32766UL, 32767UL] {
        check(EXP2M1, sig, se, sig, se, ctrl)
        check(EXP2M1, sig, se | 32768UL, sig, se | 32768UL, ctrl)
        check(LOG, TOP + 9UL, 16384UL, sig, se, ctrl)
        check(LOG, sig, se, 0xd700000000000000UL, 16381UL, ctrl)
      }
    }
  }
}
