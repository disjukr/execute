// SPDX-License-Identifier: MIT

///|
/// Keep every reachable arm. Roots of the baseline request are labels,
/// not extra ways of entering this private function. No branch frequency
/// or stable handoff is required. Every dynamic successor is checked
/// against the committed PC by the regular region linker.
pub fn select(blocks : Array[@cfg.Block], head : UInt64) -> Array[@cfg.Block] {
  guard blocks.length() > 0 && blocks.length() <= 128 else { return [] }
  let labels = Map([])
  for index, block in blocks {
    guard !block.steps.is_empty() && !labels.contains(block.pc) else {
      return []
    }
    labels[block.pc] = index
  }
  guard labels.get(head) is Some(first) else { return [] }
  let sites = @cfg.return_sites(blocks, labels)
  let live = FixedArray::make(blocks.length(), false)
  live[first] = true
  let todo = [first]
  let body = []
  let mut work = 0
  for cursor = 0; cursor < todo.length(); cursor = cursor + 1 {
    let index = todo[cursor]
    let b = blocks[index]
    work += b.steps.length()
    guard work <= 1024 else { return [] }
    let last = b.steps[b.steps.length() - 1]
    // Discovery also enqueues the continuation after a call. Only
    // its actual target is a successor of the instruction. A unique
    // return site can bring the continuation back into the graph.
    let successors = if @cfg.call(last) {
      match @cfg.fixed_target(last) {
        Some(target) => [target]
        None => b.successors.filter(pc => pc != last.next)
      }
    } else if sites[index] >= 0 && b.successors.is_empty() {
      [blocks[sites[index]].pc]
    } else {
      b.successors
    }
    for pc in successors {
      if labels.get(pc) is Some(next) && !live[next] {
        live[next] = true
        todo.push(next)
      }
    }
    body.push({ ..b, root: index == first, successors, })
  }
  let ordered = @cfg.layout(body)
  if ordered[0].pc == head {
    ordered
  } else {
    []
  }
}
