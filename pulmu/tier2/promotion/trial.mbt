// SPDX-License-Identifier: MIT

///|
/// Page promotions compare long invocations. A nominated private
/// path can have many tiny invocations per loop. Compare windows of
/// linked execution at the same PC so the clock stays off that edge.
pub struct Trial {
  baseline : Double
  budget : UInt64
  windows : Bool
  priv mut first : Double
  priv confirm : Bool
  mut early : Double
  priv mut goal : UInt64
  priv rates : Array[Double]
  priv mut transfers : (UInt64, Array[Double], Array[Double])?
  mut measured : UInt64
  priv mut skip : Int32
  mut left : Int32
  priv mut retired : UInt64
  priv mut ms : Double
}

///|
pub const MIN_TIMED = 8192UL

///|
pub fn Trial::new(
  baseline : Double,
  budget~ : UInt64 = 0UL,
  windows~ : Bool = false,
  confirm~ : Bool = false,
) -> Trial {
  {
    baseline,
    budget,
    windows,
    confirm,
    first: 0.0,
    early: 0.0,
    goal: 0UL,
    rates: [],
    transfers: None,
    measured: 0UL,
    skip: if !windows {
      2
    } else if baseline > 0.0 {
      4
    } else {
      0
    },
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
    t.measured += t.retired
    t.rates.push(t.ms * 1000000.0 / t.retired.to_double())
    t.retired = 0UL
    t.ms = 0.0
    if t.rates.length() == 5 {
      t.left = 0
    }
  }
}

///|
/// Reserve an attempt before the first clock read. Even if a trap,
/// a suspension or a different PC ends every chain, work stays bounded.
pub fn Trial::reserve(t : Trial) -> Bool {
  guard t.windows && t.left > 0 else { return false }
  t.left -= 1
  t.left > 0
}

///|
/// Measure the complete interval, including intermediate dispatches.
/// Reject windows dominated by unrelated work. A newly installed
/// module has to lose twice, with a warm-up gap between the two runs.
pub fn Trial::window(
  t : Trial,
  count : UInt64,
  own : UInt64,
  elapsed : Double,
  crossing~ : (UInt64, Int32)? = None,
) -> Unit {
  guard t.windows &&
    t.left > 0 &&
    count >= MIN_TIMED &&
    own > 0UL &&
    own <= count &&
    elapsed > 0.0 &&
    elapsed < 50.0 else {
    return
  }
  // An individual CALL or RET can be tiny inside a long closed
  // cycle. Accept it separately only if the interval has a dense
  // recurrence of the very same edge. Its per-instruction reference
  // cannot migrate to another peer or to an ordinary page trial.
  let substantial = own >= count >> 3
  let recurrent = t.baseline == 0.0 &&
    crossing is Some((_, visits)) &&
    visits >= 8 &&
    visits.to_uint64() <= own &&
    count <= visits.to_uint64() << 8
  guard substantial || recurrent else { return }
  if t.skip > 0 {
    t.skip -= 1
    return
  }
  // The last iteration ends on the nominated head, before the next
  // callee. Require multiple occurrences and charge that missing
  // tail conservatively. Mixed destinations supply no path price.
  if t.baseline == 0.0 && crossing is Some((peer, visits)) && visits >= 8 {
    let (samples, rates) = match t.transfers {
      Some((pc, values, rates)) if pc == peer => (values, rates)
      _ => {
        let fresh = []
        let rates = []
        t.transfers = Some((peer, fresh, rates))
        (fresh, rates)
      }
    }
    samples.push(elapsed * 1000000.0 / visits.to_double())
    rates.push(elapsed * 1000000.0 / count.to_double())
    if samples.length() == 5 {
      t.left = 0
    }
  }
  guard substantial else { return }
  t.measured += count
  t.rates.push(elapsed * 1000000.0 / count.to_double())
  if t.rates.length() == 5 {
    if t.baseline > 0.0 && t.first == 0.0 {
      t.rates.sort()
      t.first = t.rates[2]
      t.rates.clear()
      t.skip = 12
    } else {
      // Two short intervals may both run before the host optimizes
      // the new Wasm function. Confirm a possible rollback once, only
      // for a priced path that has seen under 1.6 ms of work at the
      // faster rate. Longer or winning trials keep the usual deadline.
      if t.confirm && t.baseline > 0.0 && t.early == 0.0 {
        t.rates.sort()
        let best = t.first.min(t.rates[2])
        if best > 1.25 * t.baseline && best * t.measured.to_double() < 1600000.0 {
          t.early = best
          t.rates.clear()
          // About 1.3M guest instructions at the minimum window.
          // Allow interruptions, but bound the number of clock reads.
          t.left = 480
          t.skip = 160
          return
        }
      }
      t.left = 0
    }
  }
}

///|
/// Median nanoseconds per visit, including intervening linked calls.
/// This prices a whole interval, not the time saved by one dispatch.
pub fn Trial::interval(t : Trial, peer : UInt64) -> Double {
  guard t.transfers is Some((pc, samples, _)) &&
    pc == peer &&
    samples.length() >= 3 else {
    return 0.0
  }
  samples.sort()
  samples[samples.length() / 2]
}

///|
/// A small recurring head can stand in for a larger loop only with
/// the original transfer still active at handoff.
pub fn Trial::edge_rate(t : Trial, peer : UInt64) -> Double {
  guard t.transfers is Some((pc, _, rates)) && pc == peer && rates.length() >= 3 else {
    return 0.0
  }
  rates.sort()
  rates[rates.length() / 2]
}

///|
/// Require several independent windows before treating a rate as a
/// reference. Ignore single stalls from GC, compilation and preemption.
pub fn Trial::rate(t : Trial) -> Double {
  let n = t.rates.length()
  if t.early > 0.0 {
    // A partial confirmation does not cancel the two complete losses.
    if n < 5 {
      return t.early
    }
    t.rates.sort()
    return t.early.min(t.rates[2])
  }
  if n < 3 {
    return 0.0
  }
  if t.windows && t.baseline > 0.0 {
    guard t.first > 0.0 && n == 5 else { return 0.0 }
    t.rates.sort()
    return t.first.min(t.rates[2])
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
