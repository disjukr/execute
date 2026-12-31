// SPDX-License-Identifier: MIT

///|
/// Trace rows survive invalidation, but never keep functions or pages
/// alive. The executing CPU has at most one pending observation.
let records : Array[FixedArray[UInt64]] = []

///|
let edges : Array[UInt64] = []

///|
let pairs : Array[UInt64] = []

///|
let ready : Array[UInt64] = []

///|
/// A short untimed call cannot start a trial. Charge it only if
/// the exact balance stays positive. account() handles the crossing.
#export_name("chargeShort")
pub fn charge_short(slot : Int32, n : UInt64) -> Bool {
  guard n < @promotion.MIN_TIMED &&
    targets[slot] is Some(entry) &&
    entry.remaining > n else {
    return false
  }
  entry.remaining -= n
  true
}

///|
fn trace_call(
  tier : Int32,
  sample : FixedArray[UInt64]?,
  n : UInt64,
  stop : Int32,
) -> Unit {
  counters[0] += 1UL
  counters[tier] += n
  if sample is Some(row) {
    row[0] += 1UL
    row[1] += n
    row[2] = row[2].max(n)
    if stop == 24 {
      row[4] += 1UL
    } else if stop is (25 | 26 | 27) {
      row[3] += 1UL
    }
  }
}

///|
/// A one-shot call is still a baseline call. Its old trace row lives
/// independently of the link and of the current promotion trial.
#export_name("accountBaseline")
pub fn account_baseline(index : Int32, n : UInt64, stop : Int32) -> Unit {
  if plan.trace {
    trace_call(1, Some(records[index]), n, stop)
  }
}

///|
#export_name("account")
pub fn account(slot : Int32, n : UInt64, stop : Int32) -> Unit {
  let entry = targets[slot].unwrap()
  entry.measure(slot, n)
  if plan.trace {
    trace_call(entry.tier, entry.sample, n, stop)
  }
  if entry.remaining != 0UL {
    entry.remaining = @bounds.remaining(entry.remaining, n)
    if entry.remaining == 0UL {
      ready.push(links[slot * LINE])
      entry.refresh(slot)
    }
  }
}

///|
/// A restored baseline must not spend its next sample or timing
/// budget on the same peer. The caller just unlinked this PC. Wait
/// for the full stability threshold on a different destination.
#export_name("retryPair")
pub fn retry_pair(base : UInt64, pc : UInt64, peer : UInt64) -> Unit {
  let entry = pages[base].entries[pc]
  entry.candidate = peer
  entry.stable = Some(peer)
  entry.samples_left = 0
}

///|
/// A private open path can stop immediately if a different branch
/// becomes hot. Observe only these entries on the existing edge clock.
/// The caller arms the new binding before the first dispatch refill.
#export_name("watchPrefix")
pub fn watch_prefix(base : UInt64, pc : UInt64, steps : Int32) -> Unit {
  if steps > 0 {
    arm_prefix(base, pc, Branch(steps))
  }
}

///|
/// A hit that stops for budget or invalidation at the callee PC
/// is not evidence against the prediction.
#export_name("watchGuard")
pub fn watch_guard(
  base : UInt64,
  pc : UInt64,
  steps : Int32,
  target : UInt64,
) -> Unit {
  if steps > 0 {
    arm_prefix(base, pc, Call(steps, target))
  }
}

///|
fn arm_prefix(base : UInt64, pc : UInt64, watch : PrefixWatch) -> Unit {
  guard pages.get(base) is Some(page) &&
    page.entries.get(pc) is Some(e) &&
    e.tier == 2 else {
    return
  }
  e.prefix = Some(watch)
  e.samples_left = STABLE_SAMPLES
  e.stable = None
}

///|
/// A queued pair can outlive the binding which supplied it. Check the
/// active entry and the final vote again at the next slice boundary.
#export_name("prefixExit")
pub fn prefix_exit(base : UInt64, pc : UInt64, peer : UInt64) -> Bool {
  pages.get(base) is Some(page) &&
  page.entries.get(pc) is Some(e) &&
  e.tier == 2 &&
  e.prefix is Some(_) &&
  e.samples_left == 0 &&
  e.stable == Some(peer)
}

///|
/// A single-entry component can absorb both labels in its private
/// graph without covering their public transfer. Observe one more
/// full window on the original edge clock. A join, invalidation or
/// changed destination must establish its own votes.
#export_name("publicCycle")
pub fn public_cycle(pc : UInt64, peer : UInt64, arm : Bool) -> Bool {
  guard timing.restart_paths &&
    pc != peer &&
    pages.get(pc & 0xfffffffffffff000UL) is Some(left) &&
    pages.get(peer & 0xfffffffffffff000UL) is Some(right) &&
    left.entries.get(pc) is Some(a) &&
    right.entries.get(peer) is Some(b) &&
    a.tier == 1 &&
    b.tier == 1 &&
    a.samples_left == 0 &&
    b.samples_left == 0 &&
    a.candidate == peer &&
    b.candidate == pc &&
    a.stable == Some(peer) &&
    b.stable == Some(pc) else {
    return false
  }
  if arm {
    a.samples_left = STABLE_SAMPLES
    a.stable = None
  }
  true
}

///|
#export_name("sampleEdge")
pub fn sample_edge(
  slot : Int32,
  from : UInt64,
  to : UInt64,
  tier : Int32,
  retired : UInt64,
) -> Unit {
  if plan.trace {
    counters[7] += 1UL
    if edges.length() < 4 * 4096 {
      edges.push(from)
      edges.push(to)
      edges.push(tier.to_uint64())
      edges.push(retired)
    }
  }
  guard targets[slot] is Some(e) && links[slot * LINE] == from else { return }
  // The bounded edge log can drop samples between snapshots. Keep the
  // nomination evidence with the exact baseline binding, even after a join.
  if tier == 1 && e.sample is Some(row) {
    row[10] += 1UL
    if from == to {
      row[11] += 1UL
    }
  }
  if e.prefix is Some(Call(steps, target)) {
    // The vote is for restoring the sender, never for installing a
    // new target. Consecutive misses on different callbacks agree.
    // Keep the actual crossing in the queue, even for recursion.
    if retired != steps.to_uint64() || to == target {
      e.samples_left = STABLE_SAMPLES
      e.stable = None
    } else if e.samples_left > 0 {
      e.samples_left -= 1
      if e.samples_left == 0 {
        e.stable = Some(to)
        pairs.push(from)
        pairs.push(to)
      }
    }
    return
  }
  if e.prefix is Some(Branch(steps)) {
    // Require consecutive votes. A queue entry is only a hint: a
    // full traversal or another first-block target can revoke it.
    if from == to || retired != steps.to_uint64() {
      e.samples_left = STABLE_SAMPLES
      e.stable = None
      return
    }
    if e.samples_left == 0 && e.candidate != to {
      e.samples_left = STABLE_SAMPLES
      e.stable = None
    }
  }
  if e.samples_left < 0 || (e.samples_left == 0 && e.candidate == to) {
    return
  }
  if e.stable is Some(previous) && previous == to {
    e.candidate = to
    e.samples_left = 0
    return
  }
  if e.samples_left == STABLE_SAMPLES || e.candidate != to {
    e.candidate = to
    e.samples_left = STABLE_SAMPLES
  }
  e.samples_left -= 1
  if tier == 1 && from != to && e.sample is Some(row) {
    row[12] = row[12].max((STABLE_SAMPLES - e.samples_left).to_uint64())
    if e.samples_left == 0 {
      row[13] += 1UL
    }
  }
  if timing.paths &&
    e.samples_left == STABLE_SAMPLES / 2 &&
    from != to &&
    e.tier == 1 &&
    e.remaining == 0UL &&
    e.trial is None {
    // Start at the halfway point. A worker can return before a full
    // slice has run after the final edge observation.
    e.trial = Some(@promotion.Trial::new(0.0, windows=true))
    e.refresh(slot)
  }
  if e.samples_left == 0 {
    e.stable = Some(to)
    if from != to {
      pairs.push(from)
      pairs.push(to)
    }
  }
}

///|
#export_name("jitMetric")
pub fn jit_metric(index : Int32, slot : Int32) -> UInt64 {
  records[index][slot]
}

///|
/// Eligibility, outgoing samples, self samples, longest external run
/// towards a nomination and queued pairs, per installation. A separate
/// export lets the trace reader consume older execution images too.
#export_name("pairMetric")
pub fn pair_metric(index : Int32, slot : Int32) -> UInt64 {
  records[index][9 + slot]
}

///|
#export_name("edgeCount")
pub fn edge_count() -> Int32 {
  edges.length() / 4
}

///|
#export_name("takeEdge")
pub fn take_edge() -> UInt64 {
  edges.pop().unwrap()
}

///|
#export_name("hotCount")
pub fn hot_count() -> Int32 {
  ready.length()
}

///|
#export_name("takeHot")
pub fn take_hot() -> UInt64 {
  ready.pop().unwrap()
}

///|
/// Queued PCs can outlive the binding that earned the review.
/// A fresh join at the same PC must finish its own countdown.
#export_name("promotionDue")
pub fn promotion_due(pc : UInt64) -> Bool {
  pages.get(pc & 0xfffffffffffff000UL) is Some(page) &&
  page.entries.get(pc) is Some({ tier: 1, remaining: 0UL, .. })
}

///|
#export_name("pairCount")
pub fn pair_count() -> Int32 {
  pairs.length() / 2
}

///|
#export_name("takePair")
pub fn take_pair() -> UInt64 {
  pairs.pop().unwrap()
}
