// SPDX-License-Identifier: MIT

///|
/// Compare only long executions of the same external PC. Tiny entries
/// would measure the host clock itself. A limited number of calls also
/// bounds the cost when a loop suddenly becomes a short path.
priv struct Trial {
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
fn Trial::new(baseline : Double, budget~ : UInt64 = 0UL) -> Trial {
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
extern "wasm" fn clock() -> Double = "env" "clock"

///|
let assessed : Array[(UInt64, Trial)] = []

///|
priv struct Timing {
  mut enabled : Bool
  mut price : Bool
  mut timer : DispatchTimer?
  mut start : Double
  mut sampled : Double
}

///|
let timing : Timing = {
  enabled: false,
  price: false,
  timer: None,
  start: -1.0,
  sampled: -1.0,
}

///|
#export_name("timing")
pub fn configure_timing(enabled : Bool, price : Bool, sampling : Bool) -> Unit {
  timing.enabled = enabled
  timing.price = price
  if sampling && plan.trace {
    timing.timer = Some({
      seed: 1U,
      left: 1,
      previous: -1,
      ended: 0.0,
      totals: FixedArray::make(50, 0UL),
    })
  } else {
    timing.timer = None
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
  guard pages.get(pc & 0xfffffffffffff000UL) is Some(page) &&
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
fn next_trial(old : Entry?, joined : Bool, tier : Int32) -> Trial? {
  if joined {
    return old.unwrap().trial
  }
  if tier == 2 && old is Some({ tier: 1, trial: Some(t), .. }) {
    let rate = t.rate()
    if rate > 0.0 {
      return Some(Trial::new(rate))
    }
  }
  None
}

///|
#export_name("beginBody")
pub fn begin_body(slot : Int32, budget : UInt64) -> Unit {
  let entry = targets[slot].unwrap()
  if plan.trace {
    floating.tier = entry.tier
  }
  if timing.timer is Some(timer) {
    timing.sampled = timer.begin(entry.tier)
    // The first call can have a short budget. Replace its entry
    // timestamp until this PC actually retires work. Use the timer's
    // own sample when it is already measuring the current call.
    if entry.tier == 1 && entry.sample is Some(row) && row[1] == 0UL {
      let now = if timing.sampled >= 0.0 {
        timing.sampled
      } else {
        sample_time()
      }
      row[8] = (now * 1000000.0).to_uint64()
    }
  }
  timing.start = if budget >= MIN_TIMED && entry.trial is Some(t) && t.left > 0 {
    clock()
  } else {
    -1.0
  }
}

///|
fn Entry::measure(entry : Entry, slot : Int32, n : UInt64) -> Unit {
  if plan.trace {
    floating.tier = 0
  }
  if timing.start >= 0.0 && entry.trial is Some(t) && t.left > 0 {
    t.record(n, clock() - timing.start)
    timing.start = -1.0
    if t.left == 0 {
      if t.baseline == 0.0 {
        t.price(entry)
      } else if t.rate() > 0.0 {
        assessed.push((links[slot * LINE], t))
      }
      links[slot * LINE + 5] = entry.descriptor()
    }
  }
  if timing.sampled >= 0.0 && timing.timer is Some(timer) {
    timer.finish(timing.sampled, entry.tier, n, entry.sample)
    timing.sampled = -1.0
  }
  if n >= MIN_TIMED &&
    entry.remaining != 0UL &&
    entry.trial is None &&
    timing.enabled {
    let budget = if timing.price { entry.remaining } else { 0UL }
    entry.trial = Some(Trial::new(0.0, budget~))
    links[slot * LINE + 5] = entry.descriptor()
  }
}

///|
#export_name("trialCount")
pub fn trial_count() -> Int32 {
  assessed.length()
}

///|
#export_name("trialCost")
pub fn trial_cost(baseline : Bool) -> Double {
  let t = assessed[assessed.length() - 1].1
  if baseline {
    t.baseline
  } else {
    t.rate()
  }
}

///|
/// A guard repair or page replacement can supersede a queued decision.
#export_name("takeTrial")
pub fn take_trial() -> UInt64 {
  let (pc, t) = assessed.pop().unwrap()
  if pages.get(pc & 0xfffffffffffff000UL) is Some(page) &&
    page.entries.get(pc) is Some({ trial: Some(active), .. }) &&
    physical_equal(t, active) {
    return pc
  }
  0xffffffffffffffffUL
}
