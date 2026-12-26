// SPDX-License-Identifier: MIT

///|
/// Compare only long executions of the same external PC. Tiny entries
/// would measure the host clock itself. A limited number of calls also
/// bounds the cost when a loop suddenly becomes a short path.
pub struct Trial {
  baseline : Double
  budget : UInt64
  priv mut goal : UInt64
  priv rates : Array[Double]
  priv mut skip : Int32
  mut left : Int32
  priv mut retired : UInt64
  priv mut ms : Double
}

///|
pub const MIN_TIMED = 8192UL

///|
pub fn Trial::new(baseline : Double, budget~ : UInt64 = 0UL) -> Trial {
  {
    baseline,
    budget,
    goal: 0UL,
    rates: [],
    skip: 2,
    left: 64,
    retired: 0UL,
    ms: 0.0,
  }
}

///|
pub fn Trial::record(t : Trial, count : UInt64, elapsed : Double) -> Unit {
  t.left -= 1
  if count < MIN_TIMED || !(elapsed >= 0.0 && elapsed < 50.0) {
    return
  }
  if t.skip > 0 {
    t.skip -= 1
    return
  }
  t.retired += count
  t.ms += elapsed
  if t.retired >= 65536UL && t.ms > 0.0 {
    t.rates.push(t.ms * 1000000.0 / t.retired.to_double())
    t.retired = 0UL
    t.ms = 0.0
    if t.rates.length() == 5 {
      t.left = 0
    }
  }
}

///|
/// Require several independent windows before treating a rate as a
/// reference. Ignore single stalls from GC, compilation and preemption.
pub fn Trial::rate(t : Trial) -> Double {
  let n = t.rates.length()
  if n < 3 {
    return 0.0
  }
  t.rates.sort()
  t.rates[n / 2]
}

///|
/// The default budget assumes a saving of 0.125 ns per instruction.
/// Once we have a robust rate, use a tenth of actual Tier 1 time as
/// the candidate saving. Limit the adjustment in both directions.
/// Keep credit for earlier slices. Dispatch charges the latest call.
pub fn Trial::price(t : Trial, remaining : UInt64) -> UInt64 {
  guard t.budget > 0UL && remaining > 0UL && remaining <= t.budget else {
    return remaining
  }
  let rate = t.rate()
  guard rate > 0.0 else { return remaining }
  let factor = (1.25 / rate).clamp(min=0.5, max=4.0)
  t.goal = (t.budget.to_double() * factor).to_uint64()
  let prior = t.budget - remaining
  if t.goal > prior {
    t.goal - prior
  } else {
    1UL
  }
}

///|
/// Estimated saved milliseconds or baseline compilation cost.
pub fn Trial::estimate(t : Trial, savings : Bool) -> Double {
  guard t.goal > 0UL else { return 0.0 }
  if savings {
    t.goal.to_double() * t.rate() * 1.0e-7
  } else {
    t.budget.to_double() / 8000000.0
  }
}
