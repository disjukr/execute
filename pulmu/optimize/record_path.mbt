// SPDX-License-Identifier: MIT

///|
pub(all) struct RecordPath {
  plan : Mixed
  blocks : Int32
  count : Int32
  calls : Int32
}

///|
/// A direct call contributes its pushed code address to the same SSA
/// as its callee. A prospective return site only guides discovery.
/// record_block must prove the actual intermediate PC at every edge,
/// including the result of any overwrite of the saved address.
pub fn record_path(
  blocks : Array[@cfg.Block],
  labels : Map[UInt64, Int32],
  index : Int32,
  weights : Map[UInt64, @ir.BlockWeight]?,
) -> RecordPath? {
  let head = blocks[index]
  guard head.steps.length() < 24 &&
    head.steps.any(s => !s.stores.is_empty()) &&
    @cfg.fixed_target(head.steps[head.steps.length() - 1]) is Some(_) else {
    return None
  }
  if weights is Some(profile) {
    guard profile.get(head.pc) is Some(w) &&
      w.size == head.steps.length() &&
      w.visits >= 16 else {
      return None
    }
  }
  let steps : Array[@ir.Step] = []
  let boundaries = []
  let stack = []
  let mut calls = 0
  let mut nodes = 0
  for k = index {
    let b = blocks[k]
    guard b.pc >> 12 == head.pc >> 12 &&
      boundaries.length() < 5 &&
      steps.length() + b.steps.length() <= 24 else {
      break
    }
    for s in b.steps {
      nodes += s.nodes.length()
    }
    if nodes > 256 {
      break
    }
    steps.append(b.steps)
    boundaries.push((steps.length(), calls))
    let last = b.steps[b.steps.length() - 1]
    let target = if @cfg.fixed_target(last) is Some(pc) {
      if @cfg.call(last) {
        calls += 1
        stack.push(last.next)
      }
      pc
    } else if @cfg.returns(last) && stack.pop() is Some(site) {
      site
    } else {
      break
    }
    guard labels.get(target) is Some(next) && next != k && next != index else {
      break
    }
    continue next
  }
  // Try the longest candidate first. A second base or a dynamic return
  // can shorten the path without losing the preceding call and callee.
  while boundaries.length() >= 2 {
    let count = boundaries.length()
    let (length, calls) = boundaries.pop().unwrap()
    let prefix = steps[:length].to_owned()
    if record_block(prefix, false, path=true) is Ok(plan) &&
      (calls > 0 || plan.removed > 0 || plan.forwarded > 0 || plan.reused > 0) {
      return Some({ plan, blocks: count, count: length, calls, })
    }
  }
  None
}

///|
/// Every access here has one common checked base. All loads were
/// either forwarded or scheduled before commitment. An earlier write
/// is unobservable only when all its bytes are covered before the
/// exclusive stripe is released. Partial survivors keep their width.
fn remaining_stores(stores : Array[@ir.Store]) -> Array[@ir.Store] {
  let kept = []
  for i, first in stores {
    let mut covered = 0
    for j in (i + 1)..<stores.length() {
      let other = stores[j]
      let start = first.offset.max(other.offset)
      let end = (first.offset + first.bytes).min(other.offset + other.bytes)
      if start < end {
        covered = covered |
          (((1 << (end - start)) - 1) << (start - first.offset))
      }
    }
    if covered != (1 << first.bytes) - 1 {
      kept.push(first)
    }
  }
  kept
}
