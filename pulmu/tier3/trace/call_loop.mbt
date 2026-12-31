// SPDX-License-Identifier: MIT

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
/// Stop at existing Tier 1 labels, even on a linear fallthrough. The
/// extra bytes at the end of a window can only finish an instruction.
fn loop_block(
  pages : Map[UInt64, @ir.Image],
  labels : Map[UInt64, Bool],
  start : UInt64,
  limit : Int32,
) -> @cfg.Block? {
  let base = start & 0xfffff000UL
  guard labels.get(start) == Some(true) &&
    pages.get(base) is Some(source) &&
    !source.long_mode else {
    return None
  }
  let steps = []
  let mut pc = start
  while steps.length() < limit && pc - base < 4096UL {
    let s = source.step(pc) catch { _ => return None }
    guard s.event is None && !s.barrier else { return None }
    steps.push(s)
    if s.branches || labels.contains(s.next) {
      return Some({
        pc: start,
        root: false,
        steps,
        successors: @cfg.targets(s),
      })
    }
    pc = s.next
  }
  None
}

///|
/// Follow the other arm only through the baseline's existing labels.
/// All paths must rejoin at the caller's latch via a verified RET.
/// A shared leaf has a single body, with a set of possible return PCs.
/// No indirect edge may resume in the middle of the primary path.
/// Some([]) leaves a cold or unsupported arm on the baseline.
/// None defers the entire promotion until Tier 1 has more labels.
fn loop_arm(
  pages : Map[UInt64, @ir.Image],
  labels : Map[UInt64, Bool],
  start : UInt64,
  latch : UInt64,
  missing : Array[UInt64],
) -> Array[@cfg.Block]? {
  let queue = [(start, latch)]
  let seen = Map([])
  let index : Map[UInt64, @cfg.Block] = Map([])
  let blocks = []
  let mut remaining = 384
  for pos = 0; pos < queue.length(); pos = pos + 1 {
    let (pc, site) = queue[pos]
    guard pc <= 0xffffffffUL && site <= 0xffffffffUL else { return Some([]) }
    let key = pc | (site << 32)
    if seen.contains(key) {
      continue
    }
    guard seen.length() < 64 && labels.get(pc) != Some(false) else {
      return Some([])
    }
    seen[key] = true
    let block = match index.get(pc) {
      Some(b) => b
      None => {
        guard loop_block(pages, labels, pc, remaining) is Some(b) else {
          continue
        }
        let last = b.steps[b.steps.length() - 1]
        let targets = if @cfg.returns(last) {
          []
        } else if @cfg.fixed_target(last) is Some(dst) {
          [dst]
        } else if @cfg.two_targets(b) {
          b.successors
        } else {
          continue
        }
        guard blocks.length() < 40 && !targets.contains(pc) else {
          return Some([])
        }
        let item = { ..b, successors: targets, }
        remaining -= b.steps.length()
        index[pc] = item
        blocks.push(item)
        item
      }
    }
    let last = block.steps[block.steps.length() - 1]
    if @cfg.returns(last) {
      guard site != pc else { return Some([]) }
      block.successors.push(site)
      if site != latch {
        queue.push((site, latch))
      }
    } else if @cfg.call(last) {
      guard site == latch && last.next != latch else { return Some([]) }
      // A baseline may still be joining the nested call. Installing
      // only the short return now would remove the sampled head from
      // Tier 1, preventing the enlarged graph from being nominated.
      guard labels.contains(block.successors[0]) && labels.contains(last.next) else {
        if !labels.contains(block.successors[0]) {
          missing.push(block.successors[0])
        }
        if !labels.contains(last.next) {
          missing.push(last.next)
        }
        return None
      }
      queue.push((block.successors[0], last.next))
    } else {
      for dst in block.successors {
        queue.push((dst, site))
      }
    }
  }
  // Reject branches into a main-path label even when discovered
  // after an early return. Keep only blocks that can return to the
  // latch. Unknown targets remain precise exits to their old binding.
  let reaches = Map([])
  reaches[latch] = true
  let mut changed = true
  while changed {
    changed = false
    for i = blocks.length() - 1; i >= 0; i = i - 1 {
      let b = blocks[i]
      if !reaches.contains(b.pc) &&
        b.successors.any(dst => reaches.contains(dst)) {
        reaches[b.pc] = true
        changed = true
      }
    }
  }
  guard reaches.contains(start) else { return Some([]) }
  Some(blocks.filter(b => reaches.contains(b.pc)))
}

///|
/// A closed layout can temporarily lack a nested callee that the
/// baseline is still joining. An immediately available shorter path
/// would remove a seed and prevent a later nomination.
pub(all) enum CallLoop {
  Ready(SingleEntry)
  Pending
  Unmatched
}

///|
/// Tier 1 supplies the two ends of a recurring transfer, in either
/// direction, followed by the existing block boundaries. Re-lift only
/// the selected blocks from immutable windows. Unrelated exits and
/// borrowed labels keep their own Tier 1 bodies.
pub fn call_loop(
  roots : Array[UInt64],
  pages : Map[UInt64, @ir.Image],
  missing~ : Array[UInt64] = [],
) -> CallLoop {
  guard roots.length() >= 2 && roots.length() <= 128 else { return Unmatched }
  let (head, latch) = if near_call(pages, roots[0], roots[1]) {
    (roots[1], roots[0])
  } else if near_call(pages, roots[1], roots[0]) {
    (roots[0], roots[1])
  } else {
    return Unmatched
  }
  let labels = Map([])
  for pc in roots {
    labels[pc] = true
  }
  let blocks : Array[@cfg.Block] = []
  let edges : Array[@ir.LoopEdge] = []
  let stack = [latch]
  let cold = []
  let mut alternative = None
  let mut pc = head
  let mut retired = 0
  let mut back = false
  let mut leaf = false
  let mut floating = false
  while blocks.length() < 16 {
    guard loop_block(pages, labels, pc, 128 - retired) is Some(raw) else {
      if !labels.contains(pc) {
        missing.push(pc)
      }
      return Unmatched
    }
    labels[pc] = false
    let block = { ..raw, root: pc == head, }
    let last = block.steps[block.steps.length() - 1]
    retired += block.steps.length()
    if !stack.is_empty() && block.steps.any(s => s.x87 is Some(_)) {
      floating = true
    }
    let mut transfer : @ir.LoopTransfer = Direct
    if @cfg.fixed_target(last) is Some(target) {
      if @cfg.call(last) {
        if stack.is_empty() {
          // Verify the actual instruction stream reaches the call
          // we initially recognized at the sampled continuation.
          guard target == head && last.next == latch && back && leaf && floating else {
            return Unmatched
          }
        } else {
          guard stack.length() == 1 && !leaf else { return Unmatched }
          leaf = true
        }
        stack.push(last.next)
      } else if target == head {
        return Unmatched
      }
      pc = target
    } else if @cfg.returns(last) && stack.pop() is Some(site) {
      transfer = Return
      pc = site
    } else if @cfg.two_targets(block) {
      // Follow the caller's backward loop test and the straight arm
      // of each forward test. Either may exit at its actual target.
      let taken = block.successors[0]
      guard block.successors[1] == last.next else { return Unmatched }
      if taken < last.pc {
        guard stack.is_empty() && !back else { return Unmatched }
        back = true
        cold.push(last.next)
        pc = taken
      } else {
        if leaf &&
          stack.length() == 1 &&
          labels.get(taken) == Some(true) &&
          alternative is None {
          alternative = Some(taken)
        }
        cold.push(taken)
        pc = last.next
      }
      transfer = Conditional
    } else {
      return Unmatched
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
        return Unmatched
      }
      // Interior entries require the predecessor's exact facts. Do not
      // let another arm alias a label or discard its outgoing flags.
      guard !cold.any(dst => labels.get(dst) == Some(false)) else {
        return Unmatched
      }
      if alternative is Some(entry) {
        guard loop_arm(pages, labels, entry, latch, missing) is Some(side) else {
          return Pending
        }
        if !side.any(b => b.pc != entry && cold.contains(b.pc)) {
          for b in side {
            blocks.push(b)
          }
        }
      }
      return Ready({ blocks, edges, })
    }
  }
  Unmatched
}
