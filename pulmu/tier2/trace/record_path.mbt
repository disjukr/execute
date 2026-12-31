// SPDX-License-Identifier: MIT

///|
pub(all) struct RecordPath {
  plan : @optimize.Mixed
  blocks : Int32
  count : Int32
  calls : Int32
}

///|
/// A direct call contributes its pushed code address to the same SSA
/// as its callee. A prospective return site only guides discovery.
/// The optimizer must prove the actual intermediate PC at every edge,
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
    if @optimize.mixed_path(prefix) is Ok(plan) &&
      (calls > 0 || plan.removed > 0 || plan.forwarded > 0 || plan.reused > 0) {
      return Some({ plan, blocks: count, count: length, calls, })
    }
  }
  None
}
