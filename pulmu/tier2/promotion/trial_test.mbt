// SPDX-License-Identifier: MIT

///|
test "ignore warmup, short entries and stalls before taking a median" {
  let t = @promotion.Trial::new(0.0, budget=8000000UL)
  t.record(1UL, 0.1)
  t.record(65536UL, 50.0)
  for _ in 0..<2 {
    t.record(65536UL, 10.0)
  }
  t.record(65536UL, 0.01)
  t.record(65536UL, 1.024)
  assert_eq(t.rate(), 0.0)
  assert_eq(t.price(7750000UL), 7750000UL)
  t.record(65536UL, 24.0)
  assert_eq(t.rate(), 15.625)
  assert_eq(t.price(7750000UL), 3750000UL)
  assert_eq(t.price(1UL), 1UL)
  assert_eq(t.estimate(true), 6.25)
  assert_eq(t.estimate(false), 1.0)
}

///|
test "small savings cap the new threshold and never revive spent credit" {
  let t = @promotion.Trial::new(0.0, budget=8000000UL)
  for _ in 0..<7 {
    t.record(65536UL, 0.01)
  }
  assert_eq(t.left, 0)
  assert_eq(t.price(0UL), 0UL)
  assert_eq(t.price(8000001UL), 8000001UL)
  assert_eq(t.estimate(true), 0.0)
  assert_eq(t.price(7500000UL), 31500000UL)
}

///|
test "only uninterrupted windows with enough work from this PC count" {
  let t = @promotion.Trial::new(0.0, windows=true)
  for _ in 0..<6 {
    t.window(4096UL, 4096UL, 0.01)
    t.window(65536UL, 8191UL, 0.01)
    t.window(65536UL, 65536UL, 51.0)
  }
  assert_eq(t.rate(), 0.0)
  for _ in 0..<5 {
    assert_true(t.reserve())
    t.window(65536UL, 8192UL, 1.024)
  }
  assert_eq(t.rate(), 15.625)
  assert_false(t.reserve())
  let short = @promotion.Trial::new(0.0, windows=true)
  for _ in 0..<100 {
    ignore(short.reserve())
  }
  assert_eq(short.left, 0)
  assert_eq(short.rate(), 0.0)
}

///|
test "a recurring transfer gets a price only from its own valid windows" {
  let t = @promotion.Trial::new(0.0, windows=true)
  // Short and unrelated samples earn no observable credit.
  t.window(8191UL, 8191UL, 0.04, crossing=Some((0UL, 8)))
  t.window(8192UL, 1023UL, 0.04, crossing=Some((0UL, 8)))
  t.window(8192UL, 8192UL, 0.04, crossing=Some((0UL, 7)))
  t.window(8192UL, 8192UL, 0.02, crossing=Some((7UL, 8)))
  t.window(8192UL, 4096UL, 0.032, crossing=Some((0UL, 16)))
  t.window(8192UL, 4096UL, 0.008, crossing=Some((0UL, 8)))
  assert_eq(t.interval(0UL), 0.0)
  t.window(8192UL, 4096UL, 0.5, crossing=Some((0UL, 8)))
  assert_eq(t.interval(7UL), 0.0)
  assert_eq(t.interval(0UL), 2000.0)
  assert_eq(t.left, 0)
  assert_true(t.rate() > 0.0)
}

///|
test "short loop heads require a frequent recurring transfer to the same destination" {
  let t = @promotion.Trial::new(0.0, windows=true)
  for _ in 0..<5 {
    t.window(8192UL, 32UL, 0.25, crossing=Some((8UL, 31)))
    t.window(8192UL, 31UL, 0.25, crossing=Some((8UL, 32)))
    t.window(8192UL, 96UL, 0.25)
  }
  assert_eq(t.edge_rate(8UL), 0.0)
  for _ in 0..<2 {
    t.window(8192UL, 96UL, 0.512, crossing=Some((8UL, 32)))
  }
  for _ in 0..<5 {
    t.window(8192UL, 96UL, 0.064, crossing=Some((12UL, 32)))
  }
  assert_eq(t.rate(), 0.0)
  assert_eq(t.edge_rate(8UL), 0.0)
  assert_eq(t.edge_rate(12UL), 7.8125)
  assert_eq(t.interval(12UL), 2000.0)
  assert_eq(t.left, 0)
}

///|
test "a cold optimized body must still be slow on a second interval" {
  let t = @promotion.Trial::new(15.625, windows=true)
  for _ in 0..<9 {
    assert_true(t.reserve())
    t.window(65536UL, 65536UL, 4.096)
  }
  assert_eq(t.rate(), 0.0)
  for _ in 0..<17 {
    assert_true(t.reserve())
    t.window(65536UL, 65536UL, 0.512)
  }
  assert_eq(t.rate(), 7.8125)
  assert_eq(t.measured, 655360UL)
  assert_eq(t.left, 0)
}

///|
test "only short repeated path losses call for a bounded confirmation" {
  fn interval(t : @promotion.Trial, rate : Double) -> Unit raise {
    assert_true(t.reserve())
    t.window(8192UL, 8192UL, rate * 8192.0 / 1000000.0)
  }
  for confirm in [true, false] {
    for rate in [2.0, 4.0, 8.0, 32.0] {
      let t = @promotion.Trial::new(4.0, windows=true, confirm~)
      for _ in 0..<26 {
        interval(t, rate)
      }
      assert_eq(t.measured, 81920UL)
      if confirm && rate == 8.0 {
        assert_eq(t.early, 8.0)
        for _ in 0..<160 {
          interval(t, 10.0)
        }
        assert_eq(t.measured, 81920UL)
        for x in [2.0, 3.0, 3.0, 3.0, 9.0] {
          interval(t, x)
        }
        assert_eq(t.rate(), 3.0)
        assert_eq(t.measured, 122880UL)
      } else {
        assert_eq(t.early, 0.0)
        assert_eq(t.rate(), rate)
      }
      assert_eq(t.left, 0)
    }
  }
  let t = @promotion.Trial::new(4.0, windows=true, confirm=true)
  for _ in 0..<26 {
    interval(t, 8.0)
  }
  for _ in 0..<164 {
    interval(t, 1.0)
  }
  while t.reserve() {
    ()
  }
  assert_eq(t.left, 0)
  assert_eq(t.rate(), 8.0)
}
