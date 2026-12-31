// SPDX-License-Identifier: MIT

///|
/// Only the first block is callable. Edges map the primary path in
/// order to a backedge or exit. An empty list selects ordinary checked
/// links on every arm of a graph without a prepaid spine.
pub(all) struct SingleEntry {
  blocks : Array[@cfg.Block]
  edges : Array[@ir.LoopEdge]
}

///|
/// The selected component already admitted this direct call and its
/// target under the path's cost model. Close the callee privately on
/// its own subscribed image, including the less frequent returns.
pub fn called_function(
  pages : Map[UInt64, @ir.Image],
  blocks : Array[@cfg.Block],
) -> Array[@cfg.Block]? {
  guard !blocks.is_empty() else { return None }
  let start = blocks[0].pc
  for b in blocks {
    guard !b.steps.is_empty() else { return None }
    let op = b.steps[b.steps.length() - 1]
    if (op.next == start || b.pc == start) &&
      @cfg.call(op) &&
      @cfg.fixed_target(op) is Some(target) &&
      blocks.any(f => f.pc == target && f.steps.any(s => s.x87 is Some(_))) &&
      pages.get(target & 0xfffffffffffff000UL) is Some(source) {
      return function_blocks(source, target)
    }
  }
  None
}

///|
/// Close an acyclic leaf on the already subscribed code page. The
/// sampled spine decides whether to try. It never supplies control
/// flow or numerical assumptions for a branch that wasn't observed.
/// This private graph doesn't add a single published entry.
pub fn function_blocks(
  image : @ir.Image,
  entry : UInt64,
  max_blocks~ : Int32 = 20,
  exit_calls~ : Bool = false,
) -> Array[@cfg.Block]? {
  guard entry - image.base < 4096UL else { return None }
  let pages = Map([(image.base, image)])
  let heads = Map([(entry, true)])
  let queue = [entry]
  let blocks = []
  let mut remaining = 192
  for i = 0; i < queue.length(); i = i + 1 {
    guard i < max_blocks &&
      remaining > 0 &&
      observed_block(pages, heads, queue[i], remaining, i == 0) is Some(b) else {
      return None
    }
    remaining -= b.steps.length()
    let last = b.steps[b.steps.length() - 1]
    if exit_calls && @cfg.call(last) {
      // Do not claim a block containing another CALL. Its incoming
      // edges return the original block PC and the full live state.
      // The dispatcher alone is responsible for that entire block.
      guard i > 0 else { return None }
      continue
    }
    blocks.push(b)
    if @cfg.returns(last) {
      continue
    }
    guard @cfg.fixed_target(last) is Some(_) || @cfg.two_targets(b) else {
      return None
    }
    for pc in b.successors {
      guard pc - image.base < 4096UL else { return None }
      if !heads.contains(pc) {
        heads[pc] = true
        queue.push(pc)
      }
    }
  }
  guard !exit_calls ||
    blocks.any(b => @cfg.returns(b.steps[b.steps.length() - 1])) else {
    return None
  }
  Some(blocks)
}

///|
/// A second predicted leaf shares the relocation page and uses the
/// same checked dispatch as the primary. Keep its public Tier 1
/// binding. Joining two graphs must not turn a prior exit into an
/// internal edge or create a second decoding of a common instruction.
pub fn companion_blocks(
  image : @ir.Image,
  primary : Array[@cfg.Block],
  target : UInt64,
) -> Array[@cfg.Block]? {
  guard primary.length() < 32 &&
    function_blocks(
      image,
      target,
      max_blocks=32 - primary.length(),
      exit_calls=true,
    )
    is Some(peer) else {
    return None
  }
  let seen = Map([])
  let owners = Map([])
  let blocks = []
  let mut remaining = 192
  for i, part in [primary, peer] {
    for b in part {
      remaining -= b.steps.length()
      guard remaining >= 0 else { return None }
      for s in b.steps {
        let length = s.next - s.pc
        guard length > 0UL && length <= 15UL else { return None }
        for n = 0UL; n < length; n = n + 1UL {
          let byte = s.pc + n
          guard !seen.contains(byte) else { return None }
          seen[byte] = true
        }
      }
      owners[b.pc] = i
      blocks.push(b)
    }
  }
  for b in blocks {
    for pc in b.successors {
      if owners.get(pc) is Some(owner) && owner != owners[b.pc] {
        return None
      }
    }
  }
  Some(blocks)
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
/// The last barrier on the attempted spine. It only explains a
/// rejection when no alternate component or call loop was accepted.
pub(all) enum SpineStop {
  Unspecified
  BadHead
  NoLabel
  InteriorCycle
  LowWeight
  NoBlock
  SplitPrefix
  ColdCall
  NoVotes
  WeakBranch
  WeakPath
  SideEntry
  AmbiguousReturn
  UnknownExit
  EarlyCycle
  SpineLimit
  HotTail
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
  pair_count~ : Int32,
  extend_exit~ : Bool = false,
  float_arms~ : Bool = false,
  missing~ : Array[UInt64] = [],
  stop~ : Ref[SpineStop] = Ref(Unspecified),
) -> SingleEntry? {
  guard roots.length() >= 2 &&
    roots.length() <= 128 &&
    profile.get(roots[0]) is Some(entry) &&
    entry.visits >= 8 else {
    stop.val = BadHead
    return None
  }
  let path = hot_spine(roots, pages, profile, entry, pair_count, missing, stop)
  if path is Some(spine) &&
    spine.edges.last() is Some(last) &&
    !(last.transfer is Exit) {
    return path
  }
  guard roots.any(pc => {
    profile.get(pc) is Some(w) &&
    w.visits * 8 >= entry.visits &&
    w.samples >= 4 &&
    w.taken.min(w.samples - w.taken) * 8 >= w.samples
  }) else {
    return path
  }
  match hot_component(roots, pages, profile, entry, extend_exit) {
    Some(component) => Some(component)
    None if float_arms && path is Some(spine) =>
      Some(float_leaf(spine, roots, pages, profile, entry))
    None => path
  }
}

///|
/// The sampled return goes into another body, but a split in the
/// returning leaf can still send most calls back through the baseline.
/// Keep its alternate computations with their producer. Use only
/// measured same-page labels, never the caller's incoming FP facts.
/// A join or a different RET needs a fresh block budget and a verified
/// PC like any other multi-arm region.
fn float_leaf(
  path : SingleEntry,
  roots : Array[UInt64],
  pages : Map[UInt64, @ir.Image],
  profile : Map[UInt64, @ir.BlockWeight],
  entry : @ir.BlockWeight,
) -> SingleEntry {
  let blocks = path.blocks
  let edges = path.edges
  guard edges.last() is Some({ transfer: Exit, retired, .. }) &&
    blocks.length() == edges.length() &&
    edges.any(e => e.transfer is Return) else {
    return path
  }
  let base = blocks[0].pc & 0xfffffffffffff000UL
  let labels = Map([])
  for pc in roots {
    labels[pc] = true
  }
  let seen = Map([])
  for block in blocks {
    seen[block.pc] = true
  }
  let pending = []
  fn follow(pc : UInt64) -> Unit {
    if pc - base < 4096UL && !seen.contains(pc) && labels.contains(pc) {
      pending.push(pc)
      seen[pc] = true
    }
  }
  let mut floating = false
  for i, edge in edges {
    let b = blocks[i]
    let last = b.steps[b.steps.length() - 1]
    if @cfg.call(last) || b.pc - base >= 4096UL {
      return path
    }
    if edge.transfer is Return {
      break
    }
    floating = floating || b.steps.any(s => s.x87 is Some(_))
    if floating &&
      edge.transfer is Conditional &&
      profile.get(b.pc) is Some(row) &&
      row.samples >= 4 &&
      row.taken.min(row.samples - row.taken) * 8 >= row.samples {
      for target in b.successors {
        follow(target)
      }
    }
  }
  let mut remaining = (320 - retired).min(160)
  let extra = []
  for i = 0
      i < pending.length() && extra.length() + blocks.length() < 32
      i = i + 1 {
    let pc = pending[i]
    guard profile.get(pc) is Some(row) &&
      row.visits * 8 >= entry.visits &&
      row.size <= remaining &&
      observed_block(pages, labels, pc, row.size, false) is Some(block) &&
      block.steps.length() == row.size else {
      continue
    }
    let last = block.steps[block.steps.length() - 1]
    if @cfg.call(last) {
      continue
    }
    if @cfg.fixed_target(last) is Some(dst) {
      follow(dst)
      extra.push({ ..block, successors: [dst], })
    } else if @cfg.two_targets(block) && block.successors.contains(last.next) {
      for dst in block.successors {
        let votes = if dst == last.next {
          row.samples - row.taken
        } else {
          row.taken
        }
        if row.samples >= 4 && votes * 8 >= row.samples {
          follow(dst)
        }
      }
      // A cold arm must keep its literal target for exact recovery.
      extra.push(block)
    } else if @cfg.returns(last) {
      // Do not borrow the prediction of a different return site.
      extra.push({ ..block, successors: [], })
    } else {
      continue
    }
    remaining -= row.size
  }
  if extra.any(b => b.steps.any(s => s.x87 is Some(_))) {
    { blocks: blocks + extra, edges, }
  } else {
    path
  }
}

///|
/// A frequent handoff may be part of a loop with two busy arms.
/// Find labels both reached from the entry and able to return to
/// it along measured edges. Only after closing the loop can we price
/// a final block reached from one of its busy branches. The ordinary
/// checked links handle each branch and each budget boundary.
fn hot_component(
  roots : Array[UInt64],
  pages : Map[UInt64, @ir.Image],
  profile : Map[UInt64, @ir.BlockWeight],
  entry : @ir.BlockWeight,
  extend_exit : Bool,
) -> SingleEntry? {
  let head = roots[0]
  let labels = Map([])
  for pc in roots {
    labels[pc] = true
  }
  let blocks : Array[@cfg.Block] = []
  let incoming : Map[UInt64, Array[UInt64]] = Map([])
  let queue : Array[(UInt64, Array[UInt64])] = [(head, [])]
  let seen = Map([(head, true)])
  let splits = []
  let exits : Map[UInt64, @cfg.Block]? = if extend_exit {
    Some(Map([]))
  } else {
    None
  }
  let mut budget = 320
  for i = 0; i < queue.length() && blocks.length() < 32; i = i + 1 {
    let (pc, stack) = queue[i]
    let mut after = stack
    guard profile.get(pc) is Some(row) &&
      row.visits * 8 >= entry.visits &&
      row.size <= budget &&
      observed_block(pages, labels, pc, row.size, pc == head) is Some(block) &&
      block.steps.length() == row.size else {
      continue
    }
    let last = block.steps[block.steps.length() - 1]
    let next = []
    let mut conditional = false
    if @cfg.fixed_target(last) is Some(dst) {
      if exits is Some(departures) &&
        last.branches &&
        !pages.contains(dst & 0xfffffffffffff000UL) {
        // Pay for the caller's remaining instructions, never for a
        // callee on a page outside this compilation. CALL still pushes
        // its real return address and leaves at the actual target.
        departures[pc] = { ..block, successors: [dst], }
        continue
      }
      if @cfg.call(last) {
        guard profile.get(dst) is Some(callee) &&
          inline_call(entry, row, callee, 100) else {
          continue
        }
        after = stack.copy()
        after.push(last.next)
      }
      next.push(dst)
    } else if @cfg.two_targets(block) {
      conditional = true
      guard row.samples >= 4 && block.successors.contains(last.next) else {
        continue
      }
      for dst in block.successors {
        let votes = if dst == last.next {
          row.samples - row.taken
        } else {
          row.taken
        }
        if votes * 8 >= row.samples {
          next.push(dst)
        }
      }
      if next.length() == 2 {
        splits.push((pc, next[0], next[1], last.next))
      }
    } else if @cfg.returns(last) {
      // Propagate a candidate continuation across either arm. If a
      // shared block has several callers we keep just the first
      // context. A different actual RET always exits at its real PC.
      after = stack.copy()
      match after.pop() {
        Some(site) => next.push(site)
        None => {
          let source = pages[pc & 0xfffffffffffff000UL]
          guard source.destinations(pc) is Some((to, other)) && to == other else {
            continue
          }
          next.push(to)
        }
      }
    } else {
      continue
    }
    for dst in next {
      guard labels.contains(dst) else { continue }
      match incoming.get(dst) {
        Some(parents) => parents.push(pc)
        None => incoming[dst] = [pc]
      }
      if !seen.contains(dst) {
        seen[dst] = true
        queue.push((dst, after))
      }
    }
    // Keep the literal cold arm for condition and flag analysis.
    blocks.push(
      if conditional {
        block
      } else {
        { ..block, successors: next, }
      },
    )
    budget -= row.size
  }
  guard incoming.contains(head) && !splits.is_empty() else { return None }
  let reaches = Map([(head, true)])
  let pending = [head]
  for i = 0; i < pending.length(); i = i + 1 {
    guard incoming.get(pending[i]) is Some(parents) else { continue }
    for pc in parents {
      if !reaches.contains(pc) {
        reaches[pc] = true
        pending.push(pc)
      }
    }
  }
  guard reaches.contains(roots[1]) &&
    splits.any(split => {
      let (pc, a, b, _) = split
      reaches.contains(pc) && reaches.contains(a) && reaches.contains(b)
    }) else {
    return None
  }
  let kept = blocks.filter(b => reaches.contains(b.pc))
  if exits is Some(departures) && !departures.is_empty() && kept.length() < 32 {
    // At most one extra block. As for inline_call, charge four points
    // per added instruction. One crossing can save at most 100 points.
    // A hot destination with many other callers cannot bid their votes.
    let mut best = None
    let mut gain = 0
    for (pc, a, b, fallthrough) in splits {
      guard reaches.contains(pc) else { continue }
      let branch = profile[pc]
      for target in [a, b] {
        guard departures.get(target) is Some(block) &&
          block.steps.length() <= budget else {
          continue
        }
        let votes = if target == fallthrough {
          branch.samples - branch.taken
        } else {
          branch.taken
        }
        let share = votes.min(profile[target].visits).min(entry.visits)
        let net = share * 100 - entry.visits * block.steps.length() * 4
        if net > gain {
          gain = net
          best = Some(block)
        }
      }
    }
    if best is Some(block) {
      kept.push(block)
    }
  }
  // Empty edges means there is no straight-line prefix whose entire
  // budget can be prepaid. Each destination checks its own budget.
  Some({ blocks: kept, edges: [], })
}

///|
/// The two seed owners may have a profitable prefix even if following
/// another body would split that body before a busy continuation.
/// Stop only at a real crossing out of the original pair, after the
/// observed peer. A conditional with a second interior arm cannot
/// claim that saving. No new instructions need to be lifted here.
fn prefix_boundary(
  roots : Array[UInt64],
  pair_count : Int32,
  blocks : Array[@cfg.Block],
  edges : Array[@ir.LoopEdge],
) -> Int32? {
  guard pair_count >= 2 && pair_count < roots.length() else { return None }
  let initial = Map([])
  for i in 0..<pair_count {
    initial[roots[i]] = true
  }
  let mut reached = false
  for i, edge in edges {
    if blocks[i].pc == roots[1] {
      reached = true
    }
    if !initial.contains(edge.expected) {
      guard reached && !(edge.transfer is Conditional) else { return None }
      return Some(i + 1)
    }
  }
  None
}

///|
fn hot_spine(
  roots : Array[UInt64],
  pages : Map[UInt64, @ir.Image],
  profile : Map[UInt64, @ir.BlockWeight],
  entry : @ir.BlockWeight,
  pair_count : Int32,
  missing : Array[UInt64],
  stop : Ref[SpineStop],
) -> SingleEntry? {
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
  stop.val = SpineLimit
  while blocks.length() < 32 && retired < 192 {
    if !labels.contains(pc) && !cold.contains(pc) {
      missing.push(pc)
      stop.val = NoLabel
      break
    }
    guard labels.get(pc) == Some(true) && !cold.contains(pc) else {
      stop.val = InteriorCycle
      break
    }
    guard profile.get(pc) is Some(row) && row.visits * 4 >= entry.visits else {
      stop.val = LowWeight
      break
    }
    guard observed_block(
        pages,
        labels,
        pc,
        row.size.min(192 - retired),
        pc == head,
      )
      is Some(block) else {
      stop.val = NoBlock
      break
    }
    labels[pc] = false
    blocks.push(block)
    retired += block.steps.length()
    // Leave the actual PC at a terminal transfer, including a split
    // prefix. The final instruction is never replayed by the caller.
    guard block.steps.length() == row.size else {
      stop.val = SplitPrefix
      break
    }
    let last = block.steps[block.steps.length() - 1]
    let mut transfer : @ir.LoopTransfer = Direct
    let next = if @cfg.fixed_target(last) is Some(dst) {
      if @cfg.call(last) {
        guard profile.get(dst) is Some(callee) &&
          inline_call(entry, row, callee, confidence) else {
          if !labels.contains(dst) {
            missing.push(dst)
          }
          stop.val = ColdCall
          break
        }
        stack.push(last.next)
      }
      dst
    } else if @cfg.two_targets(block) {
      guard row.samples >= 4 && block.successors.contains(last.next) else {
        stop.val = NoVotes
        break
      }
      let votes = row.taken.max(row.samples - row.taken)
      guard votes * 4 >= row.samples * 3 else {
        stop.val = WeakBranch
        break
      }
      confidence = confidence * votes / row.samples
      guard confidence >= 50 else {
        stop.val = WeakPath
        break
      }
      let hot = if row.taken == votes { 1 } else { 0 }
      let index = if block.successors[0] == last.next { hot } else { 1 - hot }
      let other = block.successors[1 - index]
      // A side exit must not inherit an interior label's live facts.
      guard labels.get(other) != Some(false) else {
        stop.val = SideEntry
        break
      }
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
            _ => {
              stop.val = AmbiguousReturn
              break
            }
          }
        }
      }
    } else {
      stop.val = UnknownExit
      break
    }
    if cold.contains(next) {
      // A forward shortcut only skips prepaid blocks. Keep the
      // literal arm in the CFG so the linker checks both targets
      // and the SSA join sees both incoming definitions.
      guard labels.get(next) == Some(true) else {
        stop.val = SideEntry
        break
      }
      cold.remove(next)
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
      stop.val = EarlyCycle
      break
    }
    pc = next
  }
  // An inner loop cannot claim a crossing that it never reaches.
  guard blocks.length() >= 2 && labels.get(peer) == Some(false) else {
    return None
  }
  if !closed {
    let tail = blocks[blocks.length() - 1]
    let last = tail.steps[tail.steps.length() - 1]
    // An exit into a busy internal continuation can put the dispatch
    // straight back. A rejected callee still has a real call boundary,
    // and a split before a trap can keep its committed prefix.
    if !@cfg.call(last) &&
      tail.successors.any(pc => {
        profile.get(pc) is Some(row) && row.visits * 4 >= entry.visits
      }) {
      guard prefix_boundary(roots, pair_count, blocks, edges) is Some(count) else {
        stop.val = HotTail
        return None
      }
      while blocks.length() > count {
        ignore(blocks.pop())
      }
      while edges.length() > count {
        ignore(edges.pop())
      }
      retired = edges[count - 1].retired
    }
    let i = blocks.length() - 1
    blocks[i] = { ..blocks[i], successors: [], }
    if edges.length() > i {
      ignore(edges.pop())
    }
    edges.push({ transfer: Exit, expected: 0UL, retired, })
  }
  Some({ blocks, edges, })
}
