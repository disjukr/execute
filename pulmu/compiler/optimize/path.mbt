// SPDX-License-Identifier: MIT

///|
/// One speculative, side-effect-free SSA graph. Each check compares
/// a computed guest PC with a code address, including after relocation.
/// Until every check passes the original head state is recoverable.
pub(all) struct IntegerPath {
  step : @ir.Step
  guards : Array[(Int32, UInt64)]
  blocks : Int32
  count : Int32
  repeats : Bool
}

///|
fn safe_steps(b : @cfg.Block) -> Bool {
  for i, s in b.steps {
    guard !s.barrier &&
      s.event is None &&
      s.stores.is_empty() &&
      (!s.branches || i + 1 == b.steps.length()) else {
      return false
    }
    for n in s.nodes {
      guard pure_integer(n) ||
        n is (Count(_, _) | ByteSwap(_, _) | TrapIf(_, 18)) else {
        return false
      }
    }
  }
  true
}

///|
/// Follow direct transfers and, in the optimizing tier, observed arms
/// and biased register jumps. No target inferred from a profile
/// is trusted. The regular region retains every independent entry.
pub fn integer_path(
  blocks : Array[@cfg.Block],
  labels : Map[UInt64, Int32],
  index : Int32,
  covered : FixedArray[Bool],
  preferred : Map[UInt64, UInt64]?,
  profile : Map[UInt64, @ir.BlockWeight]?,
  optimize : Bool,
) -> IntegerPath? {
  let head = blocks[index]
  guard !covered[index] && !head.successors.is_empty() else { return None }
  let warm = profile is Some(rows) &&
    rows.get(head.pc) is Some(w) &&
    w.size == head.steps.length() &&
    w.visits >= 32
  if !warm && !optimize {
    return None
  }
  let path = []
  let mut count = 0
  let mut scratch = 0
  let mut nodes = 0
  for k = index {
    let b = blocks[k]
    guard path.length() < 6 &&
      !covered[k] &&
      !path.contains(k) &&
      b.pc >> 12 == head.pc >> 12 &&
      count + b.steps.length() <= 32 &&
      safe_steps(b) else {
      break
    }
    path.push(k)
    count += b.steps.length()
    for s in b.steps {
      scratch = scratch.max(s.nodes.length())
      nodes += s.nodes.length()
    }
    if nodes >= 256 {
      break
    }
    let last = b.steps[b.steps.length() - 1]
    let pc = match @cfg.fixed_target(last) {
      Some(to) => to
      None if optimize &&
        preferred is Some(hints) &&
        hints.get(b.pc) is Some(to) &&
        (@cfg.two_targets(b) || @cfg.targets(last).is_empty()) &&
        b.successors.contains(to) => to
      None if optimize &&
        last.branches &&
        b.successors is [to] &&
        @cfg.targets(last).is_empty() => to
      _ => break
    }
    guard labels.get(pc) is Some(dst) else { break }
    continue dst
  }
  guard path.length() > 1 && nodes <= 320 else { return None }
  let tail = blocks[path[path.length() - 1]]
  let repeats = tail.successors.contains(head.pc)
  // With no observed weight require a loop. A cold acyclic chain is
  // already served by its ordinary labels without duplicating the body.
  guard repeats || (warm && count >= 3) else { return None }
  let args = FixedArray::makei(@ir.SLOTS, i => i)
  let ids = FixedArray::make(@ir.SLOTS + scratch, 0)
  let v : Values = {
    nodes: [],
    seen: Map([]),
    facts: [],
    inputs: FixedArray::make(@ir.SLOTS, any_bits),
  }
  let guards = []
  fn resolve(id : Int32) -> Int32 {
    if id < @ir.SLOTS {
      args[id]
    } else {
      ids[id]
    }
  }
  for pos, k in path {
    let b = blocks[k]
    for s in b.steps {
      for j, node in s.nodes {
        ids[@ir.SLOTS + j] = v.fold(map_inputs(node, resolve))
      }
      commit_versions(args, s, resolve)
    }
    if pos + 1 < path.length() {
      let to = blocks[path[pos + 1]].pc
      let pc = args[@ir.PC]
      if pc >= @ir.SLOTS && v.nodes[pc - @ir.SLOTS] is CodeAddress(actual) {
        // An earlier constant may prove the predicted arm impossible.
        guard actual == to else { return None }
      } else {
        guards.push((pc, to))
        args[@ir.PC] = v.add(CodeAddress(to))
      }
    }
  }
  let step = compact(
    {
      ..tail.steps[tail.steps.length() - 1],
      pc: head.pc,
      nodes: v.nodes,
      writes: changed_versions(args),
    },
    None,
    [],
    None,
    guards=Some(guards),
  )
  for k in path {
    covered[k] = true
  }
  Some({ step, guards, blocks: path.length(), count, repeats, })
}
