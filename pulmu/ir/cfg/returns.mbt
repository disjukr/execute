// SPDX-License-Identifier: MIT

///|
pub fn call(step : @ir.Step) -> Bool {
  step.branches &&
  step.stores.length() == 1 &&
  literal(step, step.stores[0].value) == Some(step.next)
}

///|
pub fn returns(step : @ir.Step) -> Bool {
  if !step.branches || step.event is Some(_) || !step.stores.is_empty() {
    return false
  }
  let mut stack = false
  let mut target = false
  for (slot, id) in step.writes {
    if slot == @ir.SP {
      stack = true
    }
    if slot == @ir.PC &&
      id >= @ir.SLOTS &&
      step.nodes[id - @ir.SLOTS] is Load(_, 0, _) {
      target = true
    }
  }
  stack && target
}

///|
/// Include a straight-line callee already compiled for this generation.
/// Leave its previously installed entry intact. As for all predicted
/// returns, the generated code must compare the actual PC on exit.
pub fn include_leaves(
  blocks : Array[Block],
  image : (UInt64) -> @ir.Image?,
) -> Unit {
  let starts = Map([])
  for block in blocks {
    starts[block.pc] = true
  }
  let count = blocks.length()
  for i in 0..<count {
    let block = blocks[i]
    let last = block.steps[block.steps.length() - 1]
    guard call(last) && starts.contains(last.next) else { continue }
    for pc in block.successors {
      guard !starts.contains(pc) && image(pc) is Some(source) else { continue }
      let steps = []
      let mut addr = pc
      while addr - source.base < 4096UL {
        let s = source.step(addr, retain=false) catch { _ => break }
        steps.push(s)
        if s.branches {
          if returns(s) {
            blocks.push({ pc, root: false, steps, successors: [last.next], })
            starts[pc] = true
          }
          break
        }
        addr = s.next
      }
    }
  }
}

///|
/// Follow the possible continuations of in-region calls. Each block
/// changes at most twice, from unknown to unique to conflicting.
/// Nested calls have their own return site. Propagate the outer one
/// past the inner call, never through the inner callee. A result is
/// only a prediction: a RET still has to load and compare the guest PC.
pub fn return_sites(
  blocks : Array[Block],
  labels : Map[UInt64, Int32],
) -> FixedArray[Int32] {
  let n = blocks.length()
  let sites = FixedArray::make(n, -1)
  let pending = []
  fn join(pc : UInt64, site : Int32) -> Unit {
    guard labels.get(pc) is Some(i) else { return }
    if sites[i] == site || sites[i] == -2 {
      return
    }
    sites[i] = if sites[i] == -1 { site } else { -2 }
    pending.push(i)
  }
  for block in blocks {
    let last = block.steps[block.steps.length() - 1]
    if call(last) &&
      fixed_target(last) is Some(dest) &&
      labels.get(last.next) is Some(site) {
      join(dest, site)
    }
  }
  while pending.pop() is Some(i) {
    let block = blocks[i]
    let last = block.steps[block.steps.length() - 1]
    if call(last) {
      join(last.next, sites[i])
    } else {
      for pc in block.successors {
        join(pc, sites[i])
      }
    }
  }
  for i, block in blocks {
    if sites[i] < 0 ||
      sites[i] == i ||
      !returns(block.steps[block.steps.length() - 1]) {
      sites[i] = -1
    }
  }
  sites
}
