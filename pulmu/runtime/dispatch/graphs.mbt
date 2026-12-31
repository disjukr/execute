// SPDX-License-Identifier: MIT

///|
/// Weight entries by retired guest work. Sampling runs before testing
/// for the end of the quantum, including a return with no linked peer.
/// A single long call can cross the threshold without a second entry.
priv struct GraphSampling {
  mut threshold : UInt64
  mut period : UInt64
  mut interval : UInt64
  mut state : UInt32
  ready : Array[(UInt64, Entry)]
}

///|
let graphs : GraphSampling = {
  threshold: 0UL,
  period: 0UL,
  interval: 0UL,
  state: 0x618dc237U,
  ready: [],
}

///|
fn next_interval() -> UInt64 {
  // Vary the stride to avoid locking to a repeating dispatch cycle.
  graphs.state = graphs.state * 1664525U + 1013904223U
  graphs.interval = graphs.period +
    (((graphs.state >> 16).to_uint64() * graphs.period) >> 16)
  graphs.interval
}

///|
#export_name("startGraphs")
pub fn start_graphs(threshold : UInt64) -> UInt64 {
  graphs.threshold = threshold
  graphs.period = (threshold >> 3).min(8192UL).max(1UL)
  next_interval()
}

///|
#export_name("sampleGraph")
pub fn sample_graph(slot : Int32, pc : UInt64, n : UInt64) -> UInt64 {
  if graphs.threshold == 0UL {
    return 0xffffffffffffffffUL
  }
  if targets[slot] is Some(e) &&
    links[slot * LINE] == pc &&
    e.tier == 1 &&
    e.samples_left >= 0 &&
    e.graph_left != 0UL {
    let credit = graphs.interval.max(n)
    if e.graph_left > credit {
      e.graph_left -= credit
    } else if graphs.ready.length() < 32 {
      e.graph_left = 0UL
      graphs.ready.push((pc, e))
    }
  }
  next_interval()
}

///|
#export_name("graphCount")
pub fn graph_count() -> Int32 {
  graphs.ready.length()
}

///|
#export_name("takeGraph")
pub fn take_graph() -> UInt64 {
  let (pc, owner) = graphs.ready.pop().unwrap()
  if pages.get(pc & 0xfffffffffffff000UL) is Some(p) &&
    p.entries.get(pc) is Some(now) &&
    physical_equal(now, owner) {
    pc
  } else {
    0xffffffffffffffffUL
  }
}

///|
/// Reprice a deferred nomination without changing the stable-edge
/// sampler or the timing balance of a path specialization.
#export_name("deferGraph")
pub fn defer_graph(pc : UInt64, work : UInt64) -> Unit {
  if pages.get(pc & 0xfffffffffffff000UL) is Some(p) &&
    p.entries.get(pc) is Some(e) &&
    e.tier == 1 &&
    e.graph_left == 0UL {
    e.graph_left = work
  }
}
