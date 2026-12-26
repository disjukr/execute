// SPDX-License-Identifier: MIT

///|
/// A self jump with a distinct fallthrough exits once per complete
/// invocation. At a promotion boundary use one exit as a lower bound
/// on the divisor, even if the observed loop is still running.
pub fn observed_trips(b : Block, w : @ir.BlockWeight) -> Int32 {
  guard w.size == b.steps.length() &&
    w.samples >= 8 &&
    two_targets(b) &&
    b.successors.contains(b.pc) &&
    b.steps[w.size - 1].next != b.pc else {
    return 0
  }
  w.samples / (w.samples - w.taken).max(1)
}

///|
/// Match a prepared block to the decoded graph. A new entry can split
/// a block, so check the instruction count and both literal successors
/// before interpreting its taken count. Layout and speculative paths
/// retain the original PC checks and side exits.
pub fn preferred_paths(
  blocks : Array[Block],
  weights : Map[UInt64, @ir.BlockWeight],
  measure~ : ((Int32, Int32) -> Unit)? = None,
) -> Map[UInt64, UInt64]? {
  let paths = Map([])
  let mut matched = 0
  let mut slow = 0
  let mut instructions = 0
  let mut branches = 0
  let mut indirect = 0
  let mut bimorphic = 0
  for block in blocks {
    guard weights.get(block.pc) is Some(w) && block.steps.length() == w.size else {
      continue
    }
    matched += 1
    slow += w.slow.to_int()
    instructions += w.visits * w.size
    guard w.samples >= 8 else { continue }
    let last = block.steps[w.size - 1]
    if last.branches && fixed_target(last) is None && !two_targets(block) {
      indirect += 1
      // CALL discovery includes the continuation, even if it has not
      // been observed as a callee. It is never a preferred target here.
      let choices = block.successors.filter(to => {
        last.stores.is_empty() || to != last.next
      })
      if choices.length() >= 2 {
        bimorphic += 1
      }
      if w.taken * 4 >= 3 * w.samples && choices is [to, ..] {
        paths[block.pc] = to
      }
      continue
    }
    guard two_targets(block) && block.successors is [a, b] && a != b else {
      continue
    }
    let fallthrough = block.steps[w.size - 1].next
    guard a == fallthrough || b == fallthrough else { continue }
    branches += 1
    if w.taken * 4 >= 3 * w.samples {
      paths[block.pc] = if a == fallthrough { b } else { a }
    } else if w.taken * 4 <= w.samples {
      paths[block.pc] = fallthrough
    }
  }
  if measure is Some(mark) {
    mark(23, matched)
    mark(24, slow)
    mark(25, instructions)
    mark(26, branches)
    mark(27, paths.length())
    mark(37, indirect)
    mark(38, bimorphic)
  }
  if paths.is_empty() {
    None
  } else {
    Some(paths)
  }
}
