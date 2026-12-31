// SPDX-License-Identifier: MIT

///|
extern "wasm" fn clock() -> Double = "env" "clock"

///|
let assessed : Array[(UInt64, @promotion.Trial)] = []

///|
priv struct Timing {
  mut enabled : Bool
  mut paths : Bool
  mut price_paths : Bool
  mut confirm_paths : Bool
  mut restart_paths : Bool
  mut window_start : Double
  mut price : Bool
  mut timer : DispatchTimer?
  mut start : Double
  mut sampled : Double
}

///|
let timing : Timing = {
  enabled: false,
  paths: false,
  price_paths: false,
  confirm_paths: false,
  restart_paths: false,
  window_start: -1.0,
  price: false,
  timer: None,
  start: -1.0,
  sampled: -1.0,
}

///|
#export_name("timing")
pub fn configure_timing(
  enabled : Bool,
  price : Bool,
  sampling : Bool,
  paths : Bool,
  price_paths : Bool,
  confirm_paths : Bool,
) -> Unit {
  timing.enabled = enabled
  timing.paths = enabled && paths
  timing.price_paths = timing.paths && price_paths
  timing.confirm_paths = timing.price_paths && confirm_paths
  // The execution policy is independent of sampling and test clocks.
  timing.restart_paths = paths && price_paths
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
/// Recheck the entry at handoff. An evicted or superseded body has
/// no current estimate, even if a previous nomination is still queued.
#export_name("promotionEstimate")
pub fn promotion_estimate(pc : UInt64, savings : Bool) -> Double {
  guard pages.get(pc & 0xfffffffffffff000UL) is Some(page) &&
    page.entries.get(pc)
    is Some({ tier: 1, remaining: 0UL, trial: Some(t), .. }) else {
    return 0.0
  }
  t.estimate(savings)
}

///|
fn next_trial(old : Entry?, joined : Bool, tier : Int32) -> @promotion.Trial? {
  if joined {
    // A Tier 1 join changes the measured path before nomination.
    let prior = old.unwrap().trial
    return if prior is Some(t) && t.windows { None } else { prior }
  }
  let confirm = timing.confirm_paths
  // A larger private path is still measured against the original
  // Tier 1 window. The short prefix is not a new baseline.
  if tier == 2 &&
    old is Some({ tier: 2, trial: Some(t), .. }) &&
    t.windows &&
    t.baseline > 0.0 {
    return Some(@promotion.Trial::new(t.baseline, windows=true, confirm~))
  }
  if tier == 2 && old is Some({ tier: 1, trial: Some(t), .. } as e) {
    let matched = if timing.price_paths &&
      e.samples_left == 0 &&
      e.stable == Some(e.candidate) {
      t.edge_rate(e.candidate)
    } else {
      0.0
    }
    let rate = if matched > 0.0 { matched } else { t.rate() }
    if rate > 0.0 {
      return Some(@promotion.Trial::new(rate, windows=t.windows, confirm~))
    }
  }
  None
}

///|
/// At most one interval is open inside a runChain call. Its local
/// start budget and PC cannot leak into a later CPU slice.
#export_name("beginWindow")
pub fn begin_window(slot : Int32) -> Int32 {
  guard targets[slot] is Some({ trial: Some(t), .. }) && t.left > 0 else {
    links[slot * LINE + 5] = 0UL
    return 0
  }
  guard t.reserve() else {
    // Even if every final interval was interrupted, keep the earlier
    // verdict. Invalidate the descriptor before another reservation.
    if t.early > 0.0 {
      assessed.push((links[slot * LINE], t))
    }
    links[slot * LINE + 5] = 0UL
    return 0
  }
  timing.window_start = clock()
  if timing.price_paths && t.baseline == 0.0 {
    2
  } else {
    1
  }
}

///|
#export_name("finishWindow")
pub fn finish_window(
  slot : Int32,
  count : UInt64,
  own : UInt64,
  peer : UInt64,
  visits : Int32,
) -> Unit {
  guard targets[slot] is Some({ trial: Some(t), .. } as e) else { return }
  let crossing = if timing.price_paths &&
    e.tier == 1 &&
    e.candidate == peer &&
    visits >= 8 &&
    peer != 0xffffffffffffffffUL {
    Some((peer, visits))
  } else {
    None
  }
  t.window(count, own, clock() - timing.window_start, crossing~)
  if t.left == 0 {
    if t.baseline > 0.0 && t.rate() > 0.0 {
      assessed.push((links[slot * LINE], t))
    }
    links[slot * LINE + 5] = 0UL
  }
}

///|
/// An observation belongs to the live source of this exact transfer.
/// Never reuse a stale window from an evicted or joined entry.
#export_name("transferTime")
pub fn transfer_time(pc : UInt64, peer : UInt64) -> Double {
  guard timing.price_paths &&
    pages.get(pc & 0xfffffffffffff000UL) is Some(page) &&
    page.entries.get(pc)
    is Some(
      {
        tier: 1,
        trial: Some(t),
        stable: Some(to),
        candidate,
        samples_left: 0,
        ..
      },
    ) &&
    to == peer &&
    candidate == peer else {
    return 0.0
  }
  t.interval(peer)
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
    if entry.tier <= 2 && entry.sample is Some(row) && row[1] == 0UL {
      let now = if timing.sampled >= 0.0 {
        timing.sampled
      } else {
        sample_time()
      }
      row[8] = (now * 1000000.0).to_uint64()
    }
  }
  timing.start = if budget >= @promotion.MIN_TIMED &&
    entry.trial is Some(t) &&
    !t.windows &&
    t.left > 0 {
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
        entry.remaining = t.price(entry.remaining)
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
  if n >= @promotion.MIN_TIMED &&
    entry.remaining != 0UL &&
    entry.trial is None &&
    timing.enabled {
    let budget = if timing.price { entry.remaining } else { 0UL }
    entry.trial = Some(@promotion.Trial::new(0.0, budget~))
    links[slot * LINE + 5] = entry.descriptor()
  }
}

///|
#export_name("trialCount")
pub fn trial_count() -> Int32 {
  assessed.length()
}

///|
#export_name("trialWork")
pub fn trial_work() -> UInt64 {
  assessed[assessed.length() - 1].1.measured
}

///|
#export_name("trialEarly")
pub fn trial_early() -> Double {
  assessed[assessed.length() - 1].1.early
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
