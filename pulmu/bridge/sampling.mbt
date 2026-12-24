// SPDX-License-Identifier: MIT

///|
/// Independent of promotion trials. Only a diagnostic run imports this
/// clock. Use jittered intervals so a short periodic chain cannot pin
/// every sample to one member. Adjacent reads estimate the clock cost.
priv struct DispatchTimer {
  read : FuncRef[() -> Double]
  mut seed : UInt32
  mut left : Int32
  mut previous : Int32
  mut ended : Double
  totals : FixedArray[UInt64]
}

///|
#export_name("connectSampleClock")
pub fn connect_sample_clock(read : FuncRef[() -> Double]) -> Unit {
  if live.val is Some(l) && l.counters is Some(_) {
    l.timer = Some({
      read,
      seed: 1U,
      left: 1,
      previous: -1,
      ended: 0.0,
      totals: FixedArray::make(50, 0UL),
    })
  }
}

///|
fn nanoseconds(elapsed : Double) -> UInt64 {
  if elapsed >= 0.0 && elapsed < 60000.0 {
    (elapsed * 1000000.0 + 0.5).to_uint64()
  } else {
    0UL
  }
}

///|
/// Slots 0..3 count bodies per tier, 4..19 transitions, 20 the
/// clock. Store (samples, ns) for each, then retired work per tier
/// and the number of bodies eligible to be sampled.
fn DispatchTimer::begin(self : DispatchTimer, tier : Int32) -> Double {
  let totals = self.totals
  totals[46 + tier] += 1UL
  if self.previous >= 0 {
    let elapsed = (self.read)() - self.ended
    let at = 8 + 2 * (4 * self.previous + tier)
    totals[at] += 1UL
    totals[at + 1] += nanoseconds(elapsed)
    self.previous = -1
  }
  self.left -= 1
  if self.left > 0 {
    return -1.0
  }
  self.seed = self.seed * 1664525U + 1013904223U
  self.left = 257 + (self.seed >> 23).reinterpret_as_int()
  let first = (self.read)()
  let start = (self.read)()
  totals[40] += 1UL
  totals[41] += nanoseconds(start - first)
  (self.read)()
}

///|
fn DispatchTimer::finish(
  self : DispatchTimer,
  start : Double,
  tier : Int32,
  n : UInt64,
  sample : Sample?,
) -> Unit {
  let ended = (self.read)()
  let ns = nanoseconds(ended - start)
  self.totals[tier * 2] += 1UL
  self.totals[tier * 2 + 1] += ns
  self.totals[42 + tier] += n
  if sample is Some(s) {
    s.samples += 1UL
    s.ns += ns
    s.measured += n
  }
  self.previous = tier
  self.ended = (self.read)()
}

///|
#export_name("sampleMetric")
pub fn sample_metric(slot : Int32) -> UInt64 {
  guard live.val is Some({ timer: Some(timer), .. }) else { return 0UL }
  timer.totals[slot]
}
