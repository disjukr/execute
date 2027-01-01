// SPDX-License-Identifier: MIT

///|
/// A checked integer trip has no intermediate side exits. Only stores,
/// the continuation test and values consumed by the next iteration
/// need to run on every backedge. The final trip still produces every
/// architectural result, even when stopping at a page or budget limit.
priv struct WalkCarry {
  early : FixedArray[Bool]
  carry : Array[(Int32, Int32)]
  target : Int32
  condition : (Int32, Bool)?
}

///|
fn walk_carry(
  plan : @optimize.LoopBody,
  homes : FixedArray[Int32],
  pc : UInt64,
  complete~ : Bool,
) -> WalkCarry {
  // A later floating-point trip can fail its lane checks. Make every
  // preceding trip visible before starting the next one.
  let early = FixedArray::make(@ir.SLOTS + plan.nodes.length(), complete)
  let read = FixedArray::make(@ir.SLOTS, false)
  fn need(id : Int32) {
    if id < @ir.SLOTS {
      read[id] = true
    }
  }
  // Keep all live reads before all stores. Holding their results also
  // protects a late flag expression from a same-trip overwrite.
  for i, node in plan.nodes {
    if homes[i] != 0 {
      if node is Load(_, _, _) {
        early[@ir.SLOTS + i] = true
      } else {
        node.each_input(need)
      }
    }
  }
  let mut target = @ir.PC
  for (slot, id) in plan.writes {
    need(id)
    if slot == @ir.PC {
      target = id
    }
  }
  // A direct conditional latch can use its predicate without rebasing
  // either PC until exit. Other branches compare the actual target.
  let condition = if target >= @ir.SLOTS &&
    plan.nodes[target - @ir.SLOTS] is Select(pred, yes, no) &&
    yes >= @ir.SLOTS &&
    no >= @ir.SLOTS &&
    plan.nodes[yes - @ir.SLOTS] is CodeAddress(a) &&
    plan.nodes[no - @ir.SLOTS] is CodeAddress(b) &&
    a.to_int() != b.to_int() &&
    (a == pc || b == pc) {
    early[pred] = true
    Some((pred, a == pc))
  } else {
    early[target] = true
    None
  }
  for store in plan.stores {
    need(store.value)
    early[store.value] = true
  }
  let carry = if complete {
    plan.writes
  } else {
    plan.writes.filter(pair => pair.0 != @ir.PC && read[pair.0])
  }
  for (_, id) in carry {
    early[id] = true
  }
  for i = plan.nodes.length() - 1; i >= 0; i = i - 1 {
    if early[@ir.SLOTS + i] {
      plan.nodes[i].each_input(id => early[id] = true)
    }
  }
  { early, carry, target, condition, }
}

///|
fn walk_vector(n : @ir.Node) -> Bool {
  n
  is (Lanes(_, _, _, _)
  | Shuffle(_, _, _, _, _)
  | Narrow(_, _, _, _)
  | Swizzle(_, _, _)
  | PackedShift(_, _, _, _)
  | Float4Half(_, false)
  | Load(_, _, 8))
}

///|
/// Values scheduled after the last backedge outlive the ordinary
/// last-use order. Preserve their inputs across all early operations.
fn WalkCarry::vector_uses(
  schedule : WalkCarry,
  plan : @optimize.LoopBody,
  homes : FixedArray[Int32],
) -> FixedArray[Int32]? {
  let end = plan.nodes.length()
  guard plan.nodes.any(walk_vector) else { return None }
  let last = FixedArray::make(end, -1)
  fn retain(id : Int32, at : Int32) {
    if id >= @ir.SLOTS {
      let j = id - @ir.SLOTS
      last[j] = last[j].max(at)
    }
  }
  for i, node in plan.nodes {
    guard homes[i] != 0 else { continue }
    let stop = if schedule.early[@ir.SLOTS + i] { i } else { end }
    node.each_input(id => retain(id, stop))
  }
  for (_, id) in plan.writes {
    retain(id, end)
  }
  for s in plan.stores {
    retain(s.value, end)
  }
  if schedule.condition is Some((id, _)) {
    retain(id, end)
  }
  Some(last)
}

///|
/// A successful pair defines both halves at once. The destination
/// can replace a source only after both of its halves are dead.
fn Code::walk_pair(
  c : Code,
  plan : @optimize.LoopBody,
  last : FixedArray[Int32],
  i : Int32,
) -> Bool {
  let low = plan.nodes[i]
  guard walk_vector(low) else { return false }
  let mut target = c.vector_count
  for k in 0..<c.vector_count {
    let old = c.vector_ids[k] - @ir.SLOTS
    if last[old] <= i + 1 && last[old + 1] <= i + 1 {
      target = k
      break
    }
  }
  guard target < c.vector_ids.length() else { return false }
  let id = i + @ir.SLOTS
  let high = plan.nodes[i + 1]
  if low is Float4Half(source, false) &&
    high is Float4Half(second, true) &&
    source + 1 == id &&
    source == second {
    c.get(VECTOR)
    c.vector_results(i, target~)
    return true
  }
  if low is Load(_, _, 8) {
    guard high is Load(_, _, 8) &&
      plan.reads[id] is Field(a, d) &&
      plan.reads[id + 1] is Field(b, e) &&
      a == b &&
      e == d + 8 else {
      return false
    }
    c.get(c.slot(@ir.SLOTS + a))
    c.op(0xfd)
    c.mem(0x00, 0, d)
    c.vector_results(i, target~)
    return true
  }
  c.pair(low, high, i, target~)
}

///|
fn Code::walk_exit(
  c : Code,
  plan : @optimize.LoopBody,
  schedule : WalkCarry,
  homes : FixedArray[Int32],
  pc : UInt64,
  w : LoopWindow,
) -> Unit {
  c.retire(plan.count)
  if schedule.condition is Some((id, when_true)) {
    c.value(id)
    c.op(0x50)
    if when_true {
      c.op(0x45)
    }
  } else {
    c.value(schedule.target)
    c.address(pc)
    c.op(0x51)
  }
  c.get(FUEL)
  c.get(LOOP_LIMIT)
  c.raw(b"\x5a\x71")
  c.get(w.room)
  c.lit(w.step.to_uint64())
  c.raw(b"\x56\x71\x04\x40")
  c.assign(schedule.carry)
  c.advance_pointers(w, plan)
  c.raw(b"\x0c\x01\x0b")
  for i, node in plan.nodes {
    if homes[i] != 0 && !schedule.early[i + @ir.SLOTS] {
      c.node(node, 0, @ir.SLOTS + i)
      c.set(c.slot(homes[i]))
    }
  }
  c.assign(plan.writes)
  c.vector_count = 0
  c.aliases = None
  c.constants = None
  c.raw(b"\x0b\x0c\x01\x0b")
}
