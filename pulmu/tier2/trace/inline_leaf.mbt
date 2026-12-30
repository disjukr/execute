// SPDX-License-Identifier: MIT

///|
/// One physical site, with any number of public entrances to its
/// prefix. The standalone leaf and consumer are never duplicated in
/// the public label table. Nothing in the profile proves an edge.
pub(all) struct InlineLeaf {
  blocks : Array[@cfg.Block]
  sender : Int32
  first : Int32
  after : Int32
  steps : Int32
  exits : Int32
  confidence : Int32
}

///|
/// Expand at most the first (highest ranked) sending site of a group.
/// Reuse the trace inliner's two-edge credit. Charge for a copy of the
/// result consumer, rare exits and the RET checks in the larger body.
/// Tiny closed leaves need no extra samples once the call is admitted.
pub fn inline_leaf(
  leaf : Array[@cfg.Block],
  members : Array[@cfg.Block],
  prefix : Array[@cfg.Block],
  profile : Map[UInt64, @ir.BlockWeight]?,
) -> InlineLeaf? {
  guard !leaf.is_empty() && members.length() >= 2 else { return None }
  let caller = members[0]
  let consumer = members[1]
  let target = leaf[0].pc
  guard caller.steps.last() is Some(call) &&
    @cfg.call(call) &&
    @cfg.fixed_target(call) == Some(target) &&
    call.next == consumer.pc &&
    consumer.steps.length() <= 24 else {
    return None
  }
  let sites = if prefix.is_empty() { [caller] } else { prefix }
  let sender = sites.length() - 1
  guard sites[sender].pc == caller.pc else { return None }
  let costs = Map([])
  let mut total = 0
  for block in leaf {
    if costs.contains(block.pc) || block.steps.is_empty() {
      return None
    }
    costs[block.pc] = block
    total += block.steps.length()
  }
  let tiny = total <= 10
  let row = if tiny {
    @ir.BlockWeight::{
      visits: 1,
      size: total,
      slow: false,
      taken: 0,
      samples: 0,
    }
  } else {
    guard profile is Some(rows) &&
      rows.get(target) is Some(head) &&
      head.visits >= 8 &&
      !head.slow else {
      return None
    }
    head
  }
  let votes = Map([])
  for block in leaf {
    if tiny {
      votes[block.pc] = 1
    } else if profile is Some(rows) && rows.get(block.pc) is Some(w) && !w.slow {
      votes[block.pc] = w.visits.min(row.visits)
    }
  }
  // Keep a profitable whole leaf intact. If its copy exceeds the
  // budget, try once more without the least visited reachable class.
  // Counts are rounded together on the worker request. Never choose
  // between equally hot arms by layout, and never cut the entry.
  let mut retry = 0
  fn select(
    floor : Int32,
  ) -> (Map[UInt64, Bool], Array[UInt64], Int32, Int32, Int32)? {
    let selected = Map([(target, true)])
    let queue = [target]
    let omitted = []
    let mut coldest = row.visits
    let mut exits = 0
    let mut returns = 0
    let mut completed = 0
    let mut steps = 0
    let mut lost = 0
    for i = 0; i < queue.length(); i = i + 1 {
      if i >= 12 {
        retry = coldest
        return None
      }
      let b = costs[queue[i]]
      steps += b.steps.length()
      if steps > 44 {
        retry = coldest
        return None
      }
      let last = b.steps[b.steps.length() - 1]
      if @cfg.returns(last) {
        returns += 1
        completed += votes[b.pc]
        continue
      }
      guard !@cfg.call(last) &&
        (@cfg.fixed_target(last) is Some(_) || @cfg.two_targets(b)) else {
        return None
      }
      for to in b.successors {
        guard costs.contains(to) else { return None }
        guard votes.get(to) is Some(count) else {
          exits += 1
          continue
        }
        if count <= floor {
          exits += 1
          // A common RET can also count visits through the omitted
          // arm. Charge that destination once, but price every exit.
          if !omitted.contains(to) {
            omitted.push(to)
            lost += count
          }
        } else if !selected.contains(to) {
          coldest = coldest.min(count)
          selected[to] = true
          queue.push(to)
        }
      }
    }
    let confidence = completed.min(row.visits - lost) * 100 / row.visits
    guard confidence >= 75 else { return None }
    let charge = steps + consumer.steps.length() + 2 * exits + returns
    guard inline_call(row, row, { ..row, size: charge, }, confidence) else {
      retry = coldest
      return None
    }
    Some((selected, queue, steps, exits, confidence))
  }
  let plan = match select(0) {
    Some(_) as whole => whole
    None if !tiny && retry > 0 && retry * 4 <= row.visits => select(retry)
    None => None
  }
  guard plan is Some((selected, queue, steps, exits, confidence)) else {
    return None
  }
  // A speculative transfer to any *other* label must still leave with
  // the committed PC. In particular a RET to an interior label is not
  // permission to enter the clone or to re-execute the CALL.
  let boundary = Map([(consumer.pc, true)])
  let blocks = []
  for i, b in sites {
    guard !boundary.contains(b.pc) && !costs.contains(b.pc) else { return None }
    boundary[b.pc] = true
    if i == sender {
      blocks.push({ ..b, successors: [target], })
    } else {
      guard b.successors.all(to => !selected.contains(to) && to != consumer.pc) else {
        return None
      }
      blocks.push(b)
    }
  }
  // An outer public entry can begin in a different function and
  // return into this prefix before the selected CALL. Include those
  // validated links in SSA, even when the matching call ran before
  // the entry. No dynamic transfer can enter the clone directly.
  if sender > 0 {
    let labels = Map([])
    for i, block in sites {
      labels[block.pc] = i
    }
    let predictions = @cfg.return_sites(sites, labels)
    let destinations = []
    for i in 0..<sender {
      let end = sites[i].steps.last().unwrap()
      if @cfg.call(end) &&
        labels.contains(end.next) &&
        !destinations.contains(end.next) {
        destinations.push(end.next)
      }
    }
    for i in 0..<sender {
      let block = blocks[i]
      let end = block.steps.last().unwrap()
      if @cfg.returns(end) {
        let successors = if predictions[i] >= 0 {
          [blocks[predictions[i]].pc]
        } else if destinations.length() <= 4 {
          destinations.filter(pc => pc != block.pc)
        } else {
          []
        }
        blocks[i] = { ..block, successors, }
      } else if @cfg.call(end) && @cfg.fixed_target(end) is Some(to) {
        // Discovery also lists the continuation, which a CALL never
        // enters directly unless the target is the next instruction.
        blocks[i] = { ..block, successors: [to], }
      }
    }
  }
  guard !costs.contains(consumer.pc) else { return None }
  let first = blocks.length()
  for pc in queue {
    let b = costs[pc]
    let successors = if @cfg.returns(b.steps[b.steps.length() - 1]) {
      [consumer.pc]
    } else {
      b.successors
    }
    blocks.push({ ..b, root: false, successors, })
  }
  let after = blocks.length()
  blocks.push({ ..consumer, root: false, successors: [], })
  Some({ blocks, sender, first, after, steps, exits, confidence, })
}
