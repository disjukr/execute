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
) -> WalkCarry {
  let early = FixedArray::make(@ir.SLOTS + plan.nodes.length(), false)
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
  let carry = plan.writes.filter(pair => pair.0 != @ir.PC && read[pair.0])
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
  c.aliases = None
  c.constants = None
  c.raw(b"\x0b\x0c\x01\x0b")
}
