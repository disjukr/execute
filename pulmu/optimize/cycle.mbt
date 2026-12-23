// SPDX-License-Identifier: MIT

///|
/// Values needed on a back edge, before computing exit-only flags.
pub(all) struct Cycle {
  early : FixedArray[Bool]
  carry : Array[(Int32, Int32)]
  target : Int32
  header : Int32
}

///|
/// A complete iteration must follow a reduced commit. Reject any
/// instruction that could observe the missing outputs on a fault.
/// A repeated read is safe only for one invariant translation. Its
/// first iteration has passed the checks and the page stays cached.
pub fn cycle(s : @ir.Step) -> Cycle? {
  if !s.stores.is_empty() {
    return None
  }
  plan_cycle(s, false)
}

///|
/// The first iteration established a writable translation and excluded
/// code aliases. Shared callers must also hold its stripe. Keep every
/// store, reusing the pointer only when it is invariant and the only effect.
pub fn store_cycle(steps : Array[@ir.Step]) -> (@ir.Step, Cycle)? {
  guard steps.length() > 1 else { return None }
  let mut count = 0
  for step in steps {
    if step.barrier || step.event is Some(_) {
      return None
    }
    count += step.stores.length()
    if count > 1 {
      return None
    }
  }
  guard count == 1 else { return None }
  let s = baseline_parts(steps, false, true)[0].step
  guard plan_cycle(s, true) is Some(plan) else { return None }
  Some((s, plan))
}

///|
fn plan_cycle(s : @ir.Step, store : Bool, checked~ : Bool = false) -> Cycle? {
  guard s.branches && !s.barrier && s.event is None && s.writes.length() >= 3 else {
    return None
  }
  let stable = FixedArray::make(@ir.SLOTS + s.nodes.length(), true)
  let read = FixedArray::make(@ir.SLOTS, false)
  let mut target = None
  for (slot, id) in s.writes {
    stable[slot] = false
    // A register copy can be an output without an intermediate node.
    // Its source is still an input on the following iteration.
    if id < @ir.SLOTS {
      read[id] = true
    }
    if slot == @ir.PC {
      target = Some(id)
    }
  }
  guard target is Some(target) else { return None }
  for w in s.stores {
    if w.value < @ir.SLOTS {
      read[w.value] = true
    }
  }
  let mut header = 0
  let mut prefix = true
  for i, node in s.nodes {
    let mut invariant = true
    ignore(
      map_inputs(node, fn(id) {
        if id < @ir.SLOTS {
          read[id] = true
        }
        if !stable[id] {
          invariant = false
        }
        id
      }),
    )
    match node {
      Check(_, _, _, true) if store &&
        (invariant || checked) &&
        s.stores[0].address == @ir.SLOTS + i => ()
      Check(_, _, _, false) if !store && header == 0 && prefix && invariant =>
        header = i + 1
      Load(_, _, _) if !store => invariant = false
      Literal(_)
      | CodeAddress(_)
      | Bin(_, _, _)
      | Select(_, _, _)
      | Carry(_, _, _, _)
      | Borrow(_, _, _)
      | EvenParity(_)
      | Auxiliary(_, _, _)
      | Overflow(_, _, _, _, _)
      | Bit(_, _)
      | ByteSwap(_, _)
      | Count(_, _) => ()
      _ => return None
    }
    stable[@ir.SLOTS + i] = invariant
    prefix = prefix && invariant
  }
  let carry = s.writes.filter(pair => pair.0 != @ir.PC && read[pair.0])
  guard carry.length() + 1 < s.writes.length() else { return None }
  let early = FixedArray::make(stable.length(), false)
  early[target] = true
  for w in s.stores {
    early[w.value] = true
  }
  for (_, id) in carry {
    early[id] = true
  }
  for i = s.nodes.length() - 1; i >= 0; i = i - 1 {
    let node = s.nodes[i]
    if node is (Check(_, _, _, _) | Load(_, _, _)) {
      early[@ir.SLOTS + i] = true
    }
    if early[@ir.SLOTS + i] {
      ignore(
        map_inputs(node, fn(id) {
          early[id] = true
          id
        }),
      )
    }
  }
  if header == s.nodes.length() {
    return None
  }
  Some({ early, carry, target, header, })
}
