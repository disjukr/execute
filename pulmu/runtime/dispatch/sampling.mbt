// SPDX-License-Identifier: MIT

///|
/// Independent of promotion trials. Only a diagnostic run uses this
/// clock. Use jittered intervals so a short periodic chain cannot pin
/// every sample to one member. Adjacent reads estimate the clock cost.
priv struct DispatchTimer {
  mut seed : UInt32
  mut left : Int32
  mut previous : Int32
  mut ended : Double
  totals : FixedArray[UInt64]
}

///|
extern "wasm" fn sample_time() -> Double = "env" "sample"

///|
#export_name("beginSamples")
pub fn begin_samples() -> Unit {
  if timing.timer is Some(timer) {
    timer.previous = -1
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
/// Slots 0..4 count bodies per tier, 5..29 transitions, 30 the
/// clock. Store (samples, ns) for each, then retired work per tier
/// and the number of bodies eligible to be sampled.
fn DispatchTimer::begin(self : DispatchTimer, tier : Int32) -> Double {
  let totals = self.totals
  totals[67 + tier] += 1UL
  if self.previous >= 0 {
    let elapsed = sample_time() - self.ended
    let at = 10 + 2 * (5 * self.previous + tier)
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
  let first = sample_time()
  let start = sample_time()
  totals[60] += 1UL
  totals[61] += nanoseconds(start - first)
  sample_time()
}

///|
fn DispatchTimer::finish(
  self : DispatchTimer,
  start : Double,
  tier : Int32,
  n : UInt64,
  sample : FixedArray[UInt64]?,
) -> Unit {
  let ended = sample_time()
  let ns = nanoseconds(ended - start)
  self.totals[tier * 2] += 1UL
  self.totals[tier * 2 + 1] += ns
  self.totals[62 + tier] += n
  if sample is Some(s) {
    s[5] += 1UL
    s[6] += ns
    s[7] += n
  }
  self.previous = tier
  self.ended = sample_time()
}

///|
#export_name("sampleMetric")
pub fn sample_metric(slot : Int32) -> UInt64 {
  guard timing.timer is Some(timer) else { return 0UL }
  timer.totals[slot]
}
