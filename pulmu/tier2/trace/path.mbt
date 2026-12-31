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
      @optimize.safe_path_steps(b) else {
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
  guard @optimize.fuse_path(blocks, path, scratch) is Some((step, guards)) else {
    return None
  }
  for k in path {
    covered[k] = true
  }
  Some({ step, guards, blocks: path.length(), count, repeats, })
}
