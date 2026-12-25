// SPDX-License-Identifier: MIT

///|
let starts : Array[UInt64] = []

///|
#export_name("rootCount")
pub fn root_count() -> Int32 {
  starts.length()
}

///|
#export_name("rootPc")
pub fn root_pc(i : Int32) -> UInt64 {
  starts[i]
}

///|
fn warmed_together(seen : Int32, heat : Int32) -> Bool {
  seen >= 2 && seen.to_int64() * 4L >= heat.to_int64()
}

///|
/// Page-relative hints for a background compiler. A local destination
/// needs two visits to join a region. Counts beyond that only affect
/// root selection, which still happens on the CPU that observed them.
let baseline_hints : Array[Int32] = []

///|
const INDIRECT_HINT : Int32 = 1 << 24

///|
/// On a sweep every visited PC is a root. One hint preserves the
/// original visit count without copying the entire list twice.
const SWEEP_HINT : Int32 = 1 << 25

///|
/// Private inlining uses the original checked instructions. A pending
/// baseline and a promoted callee can both contribute those bytes.
fn Page::jit_candidate(self : Page, pc : UInt64) -> Bool {
  (self.entries.get(pc) is Some(e) && (e.tier == 1 || e.tier == 2)) ||
  (self.visits.get(pc) is Some(v) && v.val == COMPILING)
}

///|
#export_name("baselineProfile")
pub fn baseline_profile(root : UInt64, bind : Bool) -> Int32 {
  // A second, speculative request may refer to a different warm page.
  // Keep the current decoder selected for the interpreter resuming here.
  starts.clear()
  baseline_hints.clear()
  guard pages.get(root & 0xfffffffffffff000UL) is Some(page) &&
    page.image is Some(image) &&
    page.visits.get(root) is Some(cell) else {
    return -1
  }
  let heat = cell.val
  // A regular sequence of non-returning blocks can be verified from
  // page bytes alone. A table of callees can instead bind a private
  // template, whose per-entry arguments belong to this interpreter.
  let sweep = heat == 1 &&
    !image.history.many_returns() &&
    image.history.first_sweep(page.visits)
  if (heat <= 1 && !sweep) ||
    (bind && image.history.many_returns() && page.visits.length() >= 32) {
    return -1
  }
  // A single-page job cannot borrow a hot neighbor. Discover the private
  // region here so the worker receives all required page snapshots.
  fn private_edge(pc : UInt64) -> Bool {
    let other_base = pc & 0xfffffffffffff000UL
    guard other_base != image.base &&
      pages.get(other_base) is Some(other) &&
      other.epoch == page.epoch &&
      other.image is Some(_) else {
      return false
    }
    if other.jit_candidate(pc) {
      return true
    }
    other.visits.get(pc) is Some(v) &&
    v.val >= 2 &&
    v.val >= heat - 1 &&
    v.val <= heat
  }
  if page.exit_pc is Some(exit) && private_edge(exit) {
    return -1
  }
  starts.push(root)
  if sweep {
    baseline_hints.push(SWEEP_HINT | (root - image.base).to_int())
  }
  for pc, visits in page.visits {
    if visits.val >= 2 {
      baseline_hints.push((pc - image.base).to_int())
    }
    if pc != root && (sweep || warmed_together(visits.val, heat)) {
      starts.push(pc)
    }
  }
  let mut private_target = false
  image.history.each_indirect(fn(offset, target) {
    let delta = target - image.base
    if delta < 4096UL {
      baseline_hints.push(INDIRECT_HINT | (offset << 12) | delta.to_int())
    } else if private_edge(target) {
      private_target = true
    }
  })
  if private_target {
    starts.clear()
    baseline_hints.clear()
    -1
  } else {
    baseline_hints.length()
  }
}

///|
#export_name("baselineHint")
pub fn baseline_hint(i : Int32) -> Int32 {
  baseline_hints[i]
}

///|
/// Only the origin page can be shared by a single-page job. A parked
/// interpreter may have dropped its image since the original request.
#export_name("localEdges")
pub fn local_edges(base : UInt64) -> Int32 {
  baseline_hints.clear()
  if pages.get(base) is Some(page) && page.image is Some(image) {
    image.history.each_indirect(fn(offset, target) {
      let delta = target - base
      if delta < 4096UL {
        baseline_hints.push(INDIRECT_HINT | (offset << 12) | delta.to_int())
      }
    })
  }
  baseline_hints.length()
}

///|
let region_edges : Array[UInt64] = []

///|
/// Only the active CPU collects these pairs. The adapter filters out
/// unrelated targets and converts the rest to offsets before sending.
#export_name("regionEdges")
pub fn read_region_edges(base : UInt64) -> Int32 {
  region_edges.clear()
  if pages.get(base) is Some(page) && page.image is Some(image) {
    image.history.each_indirect(fn(offset, target) {
      region_edges.push(base + offset.to_uint64())
      region_edges.push(target)
    })
  }
  region_edges.length()
}

///|
#export_name("regionEdge")
pub fn region_edge(i : Int32) -> UInt64 {
  region_edges[i]
}
