// SPDX-License-Identifier: MIT

///|
/// Compare only long executions of the same external PC. Tiny entries
/// would measure the host clock itself. A limited number of calls also
/// bounds the cost when a loop suddenly becomes a short path.
priv struct Trial {
  clock : FuncRef[() -> Double]
  baseline : Double
  budget : UInt64
  mut goal : UInt64
  rates : Array[Double]
  mut skip : Int32
  mut left : Int32
  mut retired : UInt64
  mut ms : Double
}

///|
const MIN_TIMED = 8192UL

///|
fn Trial::new(
  clock : FuncRef[() -> Double],
  baseline : Double,
  budget~ : UInt64 = 0UL,
) -> Trial {
  {
    clock,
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
fn Trial::record(t : Trial, count : UInt64, elapsed : Double) -> Unit {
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
fn Trial::rate(t : Trial) -> Double {
  let n = t.rates.length()
  if n < 3 {
    return 0.0
  }
  t.rates.sort()
  t.rates[n / 2]
}

///|
#export_name("connectClock")
pub fn connect_clock(clock : FuncRef[() -> Double]) -> Unit {
  if live.val is Some(l) {
    l.clock = Some(clock)
  }
}

///|
/// Enable only with the automatic budget. Explicit instruction
/// thresholds and deterministic differential tests keep their units.
#export_name("priceLoops")
pub fn price_loops() -> Unit {
  if live.val is Some(l) {
    l.price_loops = true
  }
}

///|
/// The default budget assumes a saving of 0.125 ns per instruction.
/// Once we have a robust rate, use a tenth of actual Tier 1 time as
/// the candidate saving. Limit the adjustment in both directions.
/// Keep credit for earlier slices. account() charges the latest call.
fn Trial::price(t : Trial, entry : Entry) -> Unit {
  guard t.budget > 0UL && entry.remaining > 0UL && entry.remaining <= t.budget else {
    return
  }
  let rate = t.rate()
  guard rate > 0.0 else { return }
  let factor = (1.25 / rate).clamp(min=0.5, max=4.0)
  t.goal = (t.budget.to_double() * factor).to_uint64()
  let prior = t.budget - entry.remaining
  entry.remaining = if t.goal > prior { t.goal - prior } else { 1UL }
}

///|
/// Recheck the entry at handoff. An evicted or superseded body has
/// no current estimate, even if a previous nomination is still queued.
#export_name("promotionEstimate")
pub fn promotion_estimate(pc : UInt64, savings : Bool) -> Double {
  guard live.val is Some(l) &&
    l.pages.get(pc & 0xfffffffffffff000UL) is Some(page) &&
    page.entries.get(pc)
    is Some({ tier: 1, remaining: 0UL, trial: Some(t), .. }) &&
    t.goal > 0UL else {
    return 0.0
  }
  if savings {
    t.goal.to_double() * t.rate() * 1.0e-7
  } else {
    t.budget.to_double() / 8000000.0
  }
}

///|
fn Live::timed(
  l : Live,
  current : Link,
  trial : Trial,
  frame : UInt64,
  epoch : UInt64,
  budget : UInt64,
) -> UInt64 {
  let start = (trial.clock)()
  let n = (current.code)(frame, current.origin, epoch, current.arg, budget)
  trial.record(n, (trial.clock)() - start)
  if trial.left == 0 && trial.baseline == 0.0 {
    trial.price(current.target)
  }
  if trial.left == 0 && trial.baseline > 0.0 {
    current.account = l.counters is Some(_)
    if trial.rate() > 0.0 {
      l.assessed.push((current.pc, trial))
    }
  }
  n
}

///|
#export_name("trialCount")
pub fn trial_count() -> Int32 {
  guard live.val is Some(l) else { return 0 }
  l.assessed.length()
}

///|
#export_name("trialCost")
pub fn trial_cost(baseline : Bool) -> Double {
  let rows = live.val.unwrap().assessed
  let t = rows[rows.length() - 1].1
  if baseline {
    t.baseline
  } else {
    t.rate()
  }
}

///|
/// An invalidated page or an intervening guard repair cancels the
/// decision. Do not transfer it to a replacement at the same address.
#export_name("takeTrial")
pub fn take_trial() -> UInt64 {
  let l = live.val.unwrap()
  let (pc, t) = l.assessed.pop().unwrap()
  if l.pages.get(pc & 0xfffffffffffff000UL) is Some(page) &&
    page.entries.get(pc) is Some({ trial: Some(active), .. }) &&
    physical_equal(t, active) {
    return pc
  }
  0xffffffffffffffffUL
}
