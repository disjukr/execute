// SPDX-License-Identifier: MIT

///|
/// Only the first block is callable. Edges map the primary path in
/// order. It ends in a backedge or an explicit exit to the current PC.
pub(all) struct SingleEntry {
  blocks : Array[@cfg.Block]
  edges : Array[@ir.LoopEdge]
}

///|
/// Entry and block counters are hints. Recover every instruction from
/// an immutable window and never let a count cross a known boundary.
/// A prefix can stop before an unsupported step or a serializing event.
fn observed_block(
  pages : Map[UInt64, @ir.Image],
  labels : Map[UInt64, Bool],
  start : UInt64,
  limit : Int32,
  root : Bool,
) -> @cfg.Block? {
  let base = start & 0xfffffffffffff000UL
  guard pages.get(base) is Some(source) else { return None }
  let steps = []
  let mut pc = start
  while steps.length() < limit && pc - base < 4096UL {
    let step = source.step(pc) catch { _ => break }
    if step.event is Some(_) || step.barrier {
      break
    }
    steps.push(step)
    pc = step.next
    if step.branches || labels.contains(pc) {
      break
    }
  }
  guard !steps.is_empty() else { return None }
  let last = steps[steps.length() - 1]
  Some({ pc: start, root, steps, successors: @cfg.targets(last), })
}

///|
/// Price this particular direct call. The counts have one common
/// scale. A rarely executed large callee must earn its own expansion
/// even when another call in the same trace is profitable.
fn inline_call(
  entry : @ir.BlockWeight,
  caller : @ir.BlockWeight,
  callee : @ir.BlockWeight,
  confidence : Int32,
) -> Bool {
  let share = caller.visits.min(callee.visits).min(entry.visits)
  // A call and its return remove two transfers. Discount this credit
  // by reach probability and charge extra code per callee instruction.
  let benefit = share * confidence * 2
  let growth = entry.visits * (12 + callee.size * 4)
  benefit > growth
}

///|
/// A stable Tier 1 crossing nominates the first two entries. Visit
/// counts select only reachable successors, never disconnected hot
/// labels. Literal conditional arms retain their real order. Dynamic
/// transfers require a guard against the committed guest PC.
pub fn hot_path(
  roots : Array[UInt64],
  pages : Map[UInt64, @ir.Image],
  profile : Map[UInt64, @ir.BlockWeight],
) -> SingleEntry? {
  guard roots.length() >= 2 &&
    roots.length() <= 128 &&
    profile.get(roots[0]) is Some(entry) &&
    entry.visits >= 8 else {
    return None
  }
  let labels = Map([])
  for pc in roots {
    labels[pc] = true
  }
  let head = roots[0]
  let peer = roots[1]
  let blocks : Array[@cfg.Block] = []
  let edges : Array[@ir.LoopEdge] = []
  let stack = []
  let cold = Map([])
  let mut pc = head
  let mut retired = 0
  let mut confidence = 100
  let mut closed = false
  while blocks.length() < 32 && retired < 192 {
    guard labels.get(pc) == Some(true) &&
      !cold.contains(pc) &&
      profile.get(pc) is Some(row) &&
      row.visits * 4 >= entry.visits &&
      observed_block(pages, labels, pc, row.size.min(192 - retired), pc == head)
      is Some(block) else {
      break
    }
    labels[pc] = false
    blocks.push(block)
    retired += block.steps.length()
    // Leave the actual PC at a terminal transfer, including a split
    // prefix. The final instruction is never replayed by the caller.
    guard block.steps.length() == row.size else { break }
    let last = block.steps[block.steps.length() - 1]
    let mut transfer : @ir.LoopTransfer = Direct
    let next = if @cfg.fixed_target(last) is Some(dst) {
      if @cfg.call(last) {
        guard profile.get(dst) is Some(callee) &&
          inline_call(entry, row, callee, confidence) else {
          break
        }
        stack.push(last.next)
      }
      dst
    } else if @cfg.two_targets(block) {
      guard row.samples >= 4 && block.successors.contains(last.next) else {
        break
      }
      let votes = row.taken.max(row.samples - row.taken)
      guard votes * 4 >= row.samples * 3 else { break }
      confidence = confidence * votes / row.samples
      guard confidence >= 50 else { break }
      let hot = if row.taken == votes { 1 } else { 0 }
      let index = if block.successors[0] == last.next { hot } else { 1 - hot }
      let other = block.successors[1 - index]
      // A side exit must not inherit an interior label's live facts.
      guard labels.get(other) != Some(false) else { break }
      cold[other] = true
      transfer = Conditional
      block.successors[index]
    } else if @cfg.returns(last) {
      transfer = Return
      match stack.pop() {
        Some(site) => site
        // The entry may be inside a callee. A RET can lead to
        // another label in the same baseline before the observed
        // handoff, or to an outer caller after it. Guard the committed
        // PC on each such edge, just like an inlined return.
        None => {
          let source = pages[pc & 0xfffffffffffff000UL]
          match source.destinations(pc) {
            Some((to, other)) if to == other && labels.contains(to) => to
            None if labels.get(peer) == Some(true) => peer
            _ => break
          }
        }
      }
    } else {
      break
    }
    if cold.contains(next) {
      break
    }
    blocks[blocks.length() - 1] = if transfer is Conditional {
      block
    } else {
      { ..block, successors: [next], }
    }
    edges.push({ transfer, expected: next, retired, })
    // A public preheader can lead to an inner cycle. Keep the
    // preheader outside the repeat. The selected arm must reach the
    // actual peer and the backedge must have evidence of repetition.
    if next == head ||
      (
        labels.get(next) == Some(false) &&
        labels.get(peer) == Some(false) &&
        profile.get(next) is Some(target) &&
        target.visits >= 2 * entry.visits
      ) {
      closed = true
      break
    }
    pc = next
  }
  guard blocks.length() >= 2 else { return None }
  if !closed {
    // An existing Tier 1 body may already connect dozens of labels.
    // Only give an open prefix credit for a handoff it actually spans.
    guard labels.get(peer) == Some(false) else { return None }
    let i = blocks.length() - 1
    let tail = blocks[i]
    let last = tail.steps[tail.steps.length() - 1]
    // An exit into a busy internal continuation can put the dispatch
    // straight back. A rejected callee still has a real call boundary,
    // and a split before a trap can keep its committed prefix.
    if !@cfg.call(last) &&
      tail.successors.any(pc => {
        profile.get(pc) is Some(row) && row.visits * 4 >= entry.visits
      }) {
      return None
    }
    blocks[i] = { ..blocks[i], successors: [], }
    if edges.length() > i {
      ignore(edges.pop())
    }
    edges.push({ transfer: Exit, expected: 0UL, retired, })
  }
  Some({ blocks, edges, })
}
