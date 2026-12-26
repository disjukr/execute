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
