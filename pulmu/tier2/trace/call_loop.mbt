// SPDX-License-Identifier: MIT

///|
/// The first block is the only callable entry. Every other block has
/// one predecessor on this path, even across a nested CALL/RET pair.
pub(all) struct CallLoop {
  blocks : Array[@cfg.Block]
  edges : Array[@ir.LoopEdge]
}

///|
fn near_call(
  pages : Map[UInt64, @ir.Image],
  site : UInt64,
  callee : UInt64,
) -> Bool {
  let pc = (site - 5UL) & 0xffffffffUL
  guard pages.get(pc & 0xfffff000UL) is Some(source) && !source.long_mode else {
    return false
  }
  let s = source.step(pc) catch { _ => return false }
  s.next == site && @cfg.call(s) && @cfg.fixed_target(s) == Some(callee)
}

///|
/// Tier 1 supplies the two ends of a recurring transfer, in either
/// direction, followed by the existing block boundaries. Re-lift only
/// the selected blocks from immutable windows. Unrelated exits and
/// borrowed labels keep their own Tier 1 bodies.
pub fn call_loop(
  roots : Array[UInt64],
  pages : Map[UInt64, @ir.Image],
) -> CallLoop? {
  guard roots.length() >= 2 && roots.length() <= 128 else { return None }
  let (head, latch) = if near_call(pages, roots[0], roots[1]) {
    (roots[1], roots[0])
  } else if near_call(pages, roots[1], roots[0]) {
    (roots[0], roots[1])
  } else {
    return None
  }
  let labels = Map([])
  for pc in roots {
    labels[pc] = true
  }
  let blocks : Array[@cfg.Block] = []
  let edges : Array[@ir.LoopEdge] = []
  let stack = [latch]
  let cold = []
  let mut pc = head
  let mut retired = 0
  let mut back = false
  let mut leaf = false
  let mut floating = false
  while blocks.length() < 16 {
    let base = pc & 0xfffff000UL
    guard labels.get(pc) == Some(true) &&
      pages.get(base) is Some(source) &&
      !source.long_mode else {
      return None
    }
    labels[pc] = false
    let start = pc
    let steps = []
    while true {
      guard retired < 128 && pc - base < 4096UL else { return None }
      let s = source.step(pc) catch { _ => return None }
      guard s.event is None && !s.barrier else { return None }
      if s.x87 is Some(_) && !stack.is_empty() {
        floating = true
      }
      steps.push(s)
      retired += 1
      if s.branches || labels.contains(s.next) {
        break
      }
      pc = s.next
    }
    let last = steps[steps.length() - 1]
    let block : @cfg.Block = {
      pc: start,
      root: start == head,
      steps,
      successors: @cfg.targets(last),
    }
    let mut transfer : @ir.LoopTransfer = Direct
    if @cfg.fixed_target(last) is Some(target) {
      if @cfg.call(last) {
        if stack.is_empty() {
          // Verify the actual instruction stream reaches the call
          // we initially recognized at the sampled continuation.
          guard target == head && last.next == latch && back && leaf && floating else {
            return None
          }
        } else {
          guard stack.length() == 1 && !leaf else { return None }
          leaf = true
        }
        stack.push(last.next)
      } else if target == head {
        return None
      }
      pc = target
    } else if @cfg.returns(last) && stack.pop() is Some(site) {
      transfer = Return
      pc = site
    } else if @cfg.two_targets(block) {
      // Follow the caller's backward loop test and the straight arm
      // of each forward test. Either may exit at its actual target.
      let taken = block.successors[0]
      guard block.successors[1] == last.next else { return None }
      if taken < last.pc {
        guard stack.is_empty() && !back else { return None }
        back = true
        cold.push(last.next)
        pc = taken
      } else {
        cold.push(taken)
        pc = last.next
      }
      transfer = Conditional
    } else {
      return None
    }
    // Neither call continuations nor cold branches are entries into
    // specialized code. Preserve both literal arms for flag liveness.
    blocks.push(
      if transfer is Conditional {
        block
      } else {
        { ..block, successors: [pc], }
      },
    )
    edges.push({ transfer, expected: pc, retired, })
    if pc == head {
      guard @cfg.call(last) && last.next == latch && back && stack.length() == 1 else {
        return None
      }
      // Interior entries require the predecessor's exact facts. Do not
      // let another arm alias a label or discard its outgoing flags.
      guard !cold.any(dst => labels.get(dst) == Some(false)) else {
        return None
      }
      return Some({ blocks, edges, })
    }
  }
  None
}
