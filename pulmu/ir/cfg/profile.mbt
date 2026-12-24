// SPDX-License-Identifier: MIT

///|
/// Match a prepared block to the decoded graph. A new entry can split
/// a block, so check the instruction count and both literal successors
/// before interpreting its taken count. A hint may change label order
/// only. All edges retain the original PC checks and side exits.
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
  for block in blocks {
    guard weights.get(block.pc) is Some(w) && block.steps.length() == w.size else {
      continue
    }
    matched += 1
    slow += w.slow.to_int()
    instructions += w.visits * w.size
    guard w.samples >= 8 &&
      two_targets(block) &&
      block.successors is [a, b] &&
      a != b else {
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
  }
  if paths.is_empty() {
    None
  } else {
    Some(paths)
  }
}
