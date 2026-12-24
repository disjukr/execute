// SPDX-License-Identifier: MIT

///|
/// Keep the first entry first. For an observed baseline containing
/// calls, lay out the callee and its observed return path before the
/// rest of the roots. Forward edges reach Wasm labels directly. This
/// only changes the order of labels, never the set of accepted PCs.
fn call_layout(
  blocks : Array[@cfg.Block],
  preferred : Map[UInt64, UInt64]?,
) -> Array[@cfg.Block] {
  if preferred is None &&
    (
      blocks.length() < 4 ||
      !blocks.any(b => {
        let last = b.steps[b.steps.length() - 1]
        last.branches && !last.stores.is_empty()
      })
    ) {
    return blocks
  }
  let remaining = Map([])
  for block in blocks {
    remaining[block.pc] = block
  }
  let result = []
  for root in blocks {
    for block = root {
      guard remaining.contains(block.pc) else { break }
      remaining.remove(block.pc)
      result.push(block)
      let last = block.steps[block.steps.length() - 1]
      if preferred is Some(paths) &&
        paths.get(block.pc) is Some(to) &&
        remaining.get(to) is Some(fwd) {
        continue fwd
      }
      let mut next = None
      for to in block.successors {
        if last.branches && to == last.next && !last.stores.is_empty() {
          continue
        }
        if remaining.get(to) is Some(fwd) {
          next = Some(fwd)
          if to == last.next {
            break
          }
        }
      }
      guard next is Some(chosen) else { break }
      continue chosen
    }
  }
  result
}

///|
/// Unknown entries (including indirect calls and returns) enter through
/// a balanced search. The resulting table index is private to this module.
fn Code::lookup(
  c : Code,
  ordered : Array[(UInt64, Int32)],
  lo : Int32,
  hi : Int32,
  depth : Int32,
  plans : Array[@optimize.Plan]?,
  origin : UInt64?,
) -> Unit {
  fn compare(pc : UInt64) -> Unit {
    if origin is Some(first) {
      c.get(TARGET)
      c.lit(pc - first)
    } else {
      c.value(@ir.PC)
      c.address(pc)
    }
  }
  if hi - lo <= 3 {
    for k = lo; k < hi; k = k + 1 {
      let (pc, index) = ordered[k]
      c.lit(index.to_uint64())
      c.set(DISPATCH)
      compare(pc)
      c.op(0x51)
      if plans is Some(flow) && !flow[index].guards.is_empty() {
        // Direct links bypass lookup entirely. Independently entered
        // blocks must prove the same assumptions or resume at this PC.
        c.raw(b"\x04\x40")
        for fact in flow[index].guards {
          c.value(fact.slot)
          if fact.mask != 0xffffffffffffffffUL {
            c.lit(fact.mask)
            c.op(0x83)
          }
          c.lit(fact.expected)
          c.raw(b"\x52\x04\x40")
          c.lit(25UL)
          c.set(STOP)
          c.with_index(0x0c, depth + 4)
          c.op(0x0b)
        }
        c.with_index(0x0c, depth + 1)
        c.op(0x0b)
      } else {
        c.with_index(0x0d, depth)
      }
    }
  } else {
    let mid = (lo + hi) / 2
    compare(ordered[mid].0)
    c.raw(b"\x54\x04\x40")
    c.lookup(ordered, lo, mid, depth + 1, plans, origin)
    c.op(0x05)
    c.lookup(ordered, mid, hi, depth + 1, plans, origin)
    c.op(0x0b)
  }
}

///|
fn Code::dispatch(
  c : Code,
  blocks : Array[@cfg.Block],
  plans : Array[@optimize.Plan]?,
  series : @optimize.Series?,
) -> Map[UInt64, Int32] {
  let labels = Map([])
  let ordered = []
  let foreign = []
  for index, block in blocks {
    labels[block.pc] = index
    if series is Some(plan) && index >= plan.period {
      foreign.push((block.pc, index))
    } else {
      ordered.push((block.pc, index))
    }
  }
  ordered.sort_by((a, b) => a.0.compare(b.0))
  c.raw(b"\x02\x40")
  if series is Some(_) ||
    (
      c.short_access &&
      blocks.length() >= 4 &&
      !(c.relocate is Some((_, false)))
    ) {
    // A return often leaves the region altogether. Reject an address
    // outside its span before walking the dispatch tree. Normalize the
    // guest PC once so the tree only compares small offsets.
    let first = ordered[0].0
    c.raw(b"\x02\x40")
    c.value(@ir.PC)
    c.address(first)
    c.op(0x7d)
    c.tee(TARGET)
    let last = match series {
      Some(plan) => plan.last
      None => ordered[ordered.length() - 1].0
    }
    c.lit(last - first)
    c.raw(b"\x56\x0d\x00")
    if series is Some(plan) {
      c.get(TARGET)
      c.lit(plan.stride - 1UL)
      c.op(0x83)
      c.set(TARGET)
    }
    c.lookup(ordered, 0, ordered.length(), 1, plans, Some(first))
    c.op(0x0b)
    if !foreign.is_empty() {
      foreign.sort_by((a, b) => a.0.compare(b.0))
      c.lookup(foreign, 0, foreign.length(), 0, plans, None)
    }
  } else {
    c.lookup(ordered, 0, blocks.length(), 0, plans, None)
  }
  c.lit(1UL)
  c.set(STOP)
  c.raw(b"\x0c\x02\x0b\x03\x40")
  // All non-local back edges re-enter this dispatch loop. Forward
  // branches and terminal exits need no independent ownership timer.
  c.release_if_due()
  for _ in blocks {
    c.raw(b"\x02\x40")
  }
  c.get(DISPATCH)
  c.op(0xa7)
  c.with_index(0x0e, blocks.length())
  for i = 0; i < blocks.length(); i = i + 1 {
    c.uint(i)
  }
  c.uint(blocks.length() + 1)
  labels
}

///|
/// A forward edge branches straight to its label. A back edge only
/// needs the table index. Keep the committed PC for faults and exits.
fn Code::link(
  c : Code,
  block : @cfg.Block,
  last : @ir.Step,
  labels : Map[UInt64, Int32],
  index : Int32,
  depth : Int32,
  cycle : Bool,
  across : Bool,
  epoch_address : UInt64,
  repeating~ : Bool,
  local_batch~ : Bool,
  publish_on_lookup~ : Bool,
) -> Unit {
  c.yield_if_spent(depth)
  let fixed = if repeating { None } else { @cfg.fixed_target(last) }
  let closed = c.short_access && fixed is None && @cfg.two_targets(block)
  // Only a local self edge can repeat without crossing dispatch.
  if cycle {
    c.release_if_due()
  }
  // A fixed jump to the same PC already gets an unconditional link.
  let test_self = local_batch && fixed != Some(block.pc)
  if test_self {
    // Only the self edge may retain the stripe. Publish before any
    // other label, even when the next block is a direct fallthrough.
    c.value(@ir.PC)
    c.address(block.pc)
    c.raw(b"\x51\x0d\x00")
    c.publish_word()
  }
  let base = block.pc & 0xfffffffffffff000UL
  let stays = !repeating &&
    closed &&
    block.successors.all(target => target - base < 4096UL)
  if across && !stays {
    // A same-page jump needs no new check. On a page transition the
    // committed PC must still select bytes from the validated snapshot.
    let indirect = fixed is None
    if indirect {
      c.value(@ir.PC)
      c.address(base)
      c.op(0x7d)
      c.lit(4096UL)
      c.raw(b"\x5a\x04\x40")
    }
    if indirect || (fixed is Some(goal) && goal - base >= 4096UL) {
      if c.epoch_global || epoch_address != 0UL {
        // Both forms read the CPU's reserved epoch word without
        // entering the host or waiting for another lock.
        if c.epoch_global {
          c.raw(b"\x23\x00")
        } else {
          c.lit(epoch_address)
        }
        c.raw(b"\xfe\x11\x03\x00")
      } else {
        c.publish_word()
        c.op(0x10)
        c.version_calls.push(c.bytes.length())
        c.op(0)
      }
      c.get(EPOCH)
      c.raw(b"\x52\x04\x40")
      c.lit(9UL)
      c.set(STOP)
      c.with_index(0x0c, depth + 1 + indirect.to_int())
      c.op(0x0b)
    }
    if indirect {
      c.op(0x0b)
    }
  }
  // For an ordinary conditional jump, the second arm is implied by
  // missing the first. A known external destination cannot match any
  // dispatch label, including interior entries on this page.
  let mut tested = test_self
  for target in block.successors {
    if test_self && target == block.pc {
      continue
    }
    // CALL puts its continuation in the graph for discovery. Test
    // observed callees here. Even a call to the next instruction
    // still reaches its exact PC through the ordinary lookup below.
    if c.short_access &&
      fixed is None &&
      !repeating &&
      !closed &&
      last.branches &&
      !last.stores.is_empty() &&
      target == last.next {
      continue
    }
    if fixed is Some(goal) && target != goal {
      continue
    }
    guard labels.get(target) is Some(dst) else { continue }
    let label = if dst == index {
      0
    } else if dst < index {
      c.lit(dst.to_uint64())
      c.set(DISPATCH)
      depth - 2
    } else {
      dst - index - 1 + cycle.to_int()
    }
    if fixed == Some(target) || (closed && tested) {
      if label != 0 || dst <= index {
        c.with_index(0x0c, label)
      }
      return
    }
    c.value(@ir.PC)
    c.address(target)
    c.op(0x51)
    c.with_index(0x0d, label)
    tested = true
  }
  if fixed is Some(_) || closed {
    c.lit(1UL)
    c.set(STOP)
    c.with_index(0x0c, depth)
  } else {
    // A target absent from the observed edges can select an independent
    // label whose memory helpers require all stripes to be available.
    if publish_on_lookup {
      c.publish_word()
    }
    c.with_index(0x0c, depth - 1)
  }
}
