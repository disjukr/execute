// SPDX-License-Identifier: MIT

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
) -> Unit {
  c.yield_if_spent(depth)
  let fixed = if repeating { None } else { @cfg.fixed_target(last) }
  // Release periodically even in a pure polling loop. A large guest
  // budget must never keep other users of a stripe waiting indefinitely.
  if c.batch &&
    (
      fixed is None ||
      (fixed is Some(goal) && labels.get(goal) is Some(dst) && dst <= index)
    ) {
    c.get(RETIRED)
    c.get(SINCE)
    c.op(0x7d)
    c.lit(PUBLISH_INTERVAL)
    c.raw(b"\x5a\x04\x40")
    c.publish_word()
    c.op(0x0b)
  }
  if across {
    // A same-page jump needs no new check. On a page transition the
    // committed PC must still select bytes from the validated snapshot.
    let base = block.pc & 0xfffffffffffff000UL
    let indirect = fixed is None
    if indirect {
      c.value(@ir.PC)
      c.address(base)
      c.op(0x7d)
      c.lit(4096UL)
      c.raw(b"\x5a\x04\x40")
    }
    if indirect || (fixed is Some(goal) && goal - base >= 4096UL) {
      if epoch_address != 0UL {
        // Only private modules carry this address. Reading it cannot
        // enter the host or wait for another lock.
        c.lit(epoch_address)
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
  let closed = c.short_access && fixed is None && @cfg.two_targets(block)
  let mut tested = false
  for target in block.successors {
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
    c.with_index(0x0c, depth - 1)
  }
}
