// SPDX-License-Identifier: MIT

///|
/// A selected path may have two ways of reaching the same call. Join
/// the incoming integer definitions before lifting the callee. All
/// effects remain private until the selected return commits.
pub(all) struct LeafPrefix {
  guards : Array[(Int32, Bool)]
  extra : Int32
  // Actual return PC. The published entry can be the call block.
  return_pc : UInt64
}

///|
/// Use only edges already selected by the normal Tier 1 path analysis.
/// A missing target becomes a guard. Only a single acyclic diamond is
/// accepted. A detour that leaves the region cannot supply a value.
fn caller_routes(
  blocks : Array[@cfg.Block],
  target : UInt64,
  start : UInt64,
) -> Array[Array[@cfg.Block]]? {
  guard !blocks.is_empty() else { return None }
  guard blocks[0].pc >> 12 == start >> 12 else { return None }
  let indexed = Map([])
  for b in blocks {
    guard !indexed.contains(b.pc) && !b.steps.is_empty() else { return None }
    if b.pc >> 12 == start >> 12 {
      indexed[b.pc] = b
    }
  }
  let paths = []
  let mut left = 32
  fn visit(pc : UInt64, path : Array[@cfg.Block]) -> Bool {
    guard indexed.get(pc) is Some(b) && !path.any(a => a.pc == pc) else {
      return true
    }
    guard path.length() < 10 && left > 0 else { return false }
    left -= 1
    let trail = path.copy()
    trail.push(b)
    let last = b.steps[b.steps.length() - 1]
    if @cfg.call(last) {
      if last.next == start && @cfg.fixed_target(last) == Some(target) {
        paths.push(trail)
      }
      return paths.length() <= 2
    }
    if @cfg.fixed_target(last) is Some(next) {
      return visit(next, trail)
    }
    if @cfg.two_targets(b) {
      return visit(b.successors[0], trail) && visit(b.successors[1], trail)
    }
    true
  }
  guard visit(start, []) && !paths.is_empty() else { return None }
  Some(paths)
}

///|
/// Fixed cycles have a separate counter per return arm. A CALL entry
/// has a shorter first trip and can have two incoming paths, so its
/// diagnostic counters group completed trips by actual step count.
pub fn FloatLeaf::completion_lengths(
  plan : FloatLeaf,
  blocks : Array[@cfg.Block],
) -> Array[Int32] {
  guard plan.prefix is Some(prefix) else { return [] }
  if prefix.extra < 0 {
    return plan.counts
  }
  guard !blocks.is_empty() &&
    prefix.return_pc != blocks[0].pc &&
    blocks[0].steps.last() is Some(call) &&
    @cfg.call(call) &&
    @cfg.fixed_target(call) is Some(target) &&
    caller_routes(blocks, target, prefix.return_pc) is Some(paths) else {
    return []
  }
  let deltas = [0]
  for path in paths {
    let mut steps = 0
    for i in 0..<(path.length() - 1) {
      steps += path[i].steps.length()
    }
    if !deltas.contains(steps) {
      deltas.push(steps)
    }
  }
  let counts = []
  for n in plan.counts {
    for extra in deltas {
      if !counts.contains(n + extra) {
        counts.push(n + extra)
      }
    }
  }
  counts
}

///|
/// All memory operations here have the same snapshot and exact
/// forwarding rules as the callee. A conditional jump escaping to
/// an unselected successor is checked before any actual stack write.
fn LeafBuilder::prefix_part(
  g : LeafBuilder,
  state : LeafState,
  path : Array[@cfg.Block],
  first : Int32,
  end : Int32,
  guards : Array[(Int32, Bool)],
  split~ : Bool = false,
  arm~ : Bool = false,
) -> Bool {
  for i in first..<end {
    let b = path[i]
    state.count += b.steps.length()
    guard state.count <= 64 else { return false }
    for step in b.steps {
      guard !step.barrier &&
        step.event is None &&
        step.x87 is None &&
        (!arm || step.stores.is_empty()) &&
        g.integer(state, step, stack_writes=true) else {
        return false
      }
    }
    if @cfg.two_targets(b) && !(split && i + 1 == end) {
      guard !arm &&
        i + 1 < path.length() &&
        g.condition(state) is Some(branch_flag) else {
        return false
      }
      guards.push((branch_flag, b.successors[0] == path[i + 1].pc))
    }
  }
  true
}

///|
fn LeafBuilder::condition(g : LeafBuilder, state : LeafState) -> Int32? {
  let pc = state.regs[@ir.PC]
  if pc >= @ir.SLOTS && g.v.nodes[pc - @ir.SLOTS] is Select(branch_flag, _, _) {
    Some(branch_flag)
  } else {
    None
  }
}

///|
/// Only a directly called function with a known continuation is
/// eligible. The actual return value still controls the next trip.
fn LeafBuilder::prefix(
  g : LeafBuilder,
  state : LeafState,
  caller : Array[@cfg.Block],
  callee : UInt64,
) -> LeafPrefix? {
  guard !caller.is_empty() else { return None }
  let entry = caller[0].pc
  let mut continuation = None
  for block in caller {
    guard !block.steps.is_empty() else { return None }
    let jump = block.steps[block.steps.length() - 1]
    if @cfg.call(jump) &&
      @cfg.fixed_target(jump) == Some(callee) &&
      (jump.next == entry || block.pc == entry) {
      guard continuation is None else { return None }
      continuation = Some(jump.next)
    }
  }
  guard continuation is Some(return_pc) &&
    caller_routes(caller, callee, return_pc) is Some(paths) else {
    return None
  }
  let guards = []
  let a = paths[0]
  let stop = a.length() - 1
  let mut extra = if paths.length() == 1 {
    guard g.prefix_part(state, a, 0, stop, guards) else { return None }
    -1
  } else {
    guard g.prefix_join(state, paths, guards) is Some(cost) else { return None }
    cost
  }
  if return_pc != entry {
    // Rotation changes just the first trip. The public binding
    // starts at the call block. After a return the full prefix runs.
    // Any speculative input still needs the same read/alias proof.
    guard a[stop].pc == entry && state.stores.is_empty() else { return None }
    let first = g.v.binary(Eq, @ir.PC, g.v.add(CodeAddress(entry)))
    let zero = g.v.add(Literal(0UL))
    for i, branch_flag in guards {
      let (predicate, sense) = branch_flag
      let initial = if sense { g.v.add(Literal(1UL)) } else { zero }
      guards[i] = (g.v.fold(Select(first, initial, predicate)), sense)
    }
    let fixed = g.v.add(Literal(state.count.to_uint64()))
    let later = if extra < 0 { fixed } else { g.v.binary(Add, fixed, extra) }
    extra = g.v.fold(Select(first, zero, later))
    state.count = 0
    for slot in 0..<(@ir.OF + 1) {
      if state.regs[slot] != slot && slot != @ir.PC {
        let merged = g.v.fold(Select(first, slot, state.regs[slot]))
        state.regs[slot] = merged
        if slot < @ir.PC {
          state.origins[slot] = Some((merged, 0))
        }
      }
    }
  }
  guard g.prefix_part(state, a, stop, stop + 1, guards) else { return None }
  Some({ guards, extra, return_pc, })
}

///|
/// The two sides may read checked inputs but cannot store a value or
/// contain a second split. Their retirement counts can differ.
fn LeafBuilder::prefix_join(
  g : LeafBuilder,
  state : LeafState,
  paths : Array[Array[@cfg.Block]],
  guards : Array[(Int32, Bool)],
) -> Int32? {
  let a = paths[0]
  let b = paths[1]
  let mut common = 0
  let n = a.length().min(b.length())
  while common < n && a[common].pc == b[common].pc {
    common += 1
  }
  guard common > 0 && common < n else { return None }
  let mut suffix = 0
  while suffix < n - common &&
        a[a.length() - 1 - suffix].pc == b[b.length() - 1 - suffix].pc {
    suffix += 1
  }
  let branch = a[common - 1]
  guard suffix > 0 &&
    @cfg.two_targets(branch) &&
    branch.successors[0] == a[common].pc &&
    branch.successors[1] == b[common].pc &&
    g.prefix_part(state, a, 0, common, guards, split=true) &&
    g.condition(state) is Some(branch_flag) else {
    return None
  }
  let other = state.fork()
  guard g.prefix_part(state, a, common, a.length() - suffix, guards, arm=true) &&
    g.prefix_part(other, b, common, b.length() - suffix, guards, arm=true) else {
    return None
  }
  let base = state.count.min(other.count)
  let extra = if state.count == other.count {
    -1
  } else {
    let yes = g.v.add(Literal((state.count - base).to_uint64()))
    let no = g.v.add(Literal((other.count - base).to_uint64()))
    g.v.fold(Select(branch_flag, yes, no))
  }
  state.count = base
  for slot in 0..<(@ir.OF + 1) {
    let x = state.regs[slot]
    let y = other.regs[slot]
    if x != y {
      let merged = g.v.fold(Select(branch_flag, x, y))
      state.regs[slot] = merged
      if slot < @ir.PC {
        state.origins[slot] = Some((merged, 0))
      }
    }
  }
  guard g.prefix_part(state, a, a.length() - suffix, a.length() - 1, guards) else {
    return None
  }
  Some(extra)
}
