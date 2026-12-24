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
pub(all) struct PointerCycle {
  step : @ir.Step
  loop_body : Cycle
  cursor : Int32
  next : Int32
  extent : Int32
}

///|
/// One loaded address feeds the next trip and at least one field
/// in this trip. Every check must fit a fixed prefix of the current
/// or next record. Their bases are the only two values allowed after
/// SSA renaming, even if an instruction overwrote the same register.
pub fn pointer_cycle(steps : Array[@ir.Step]) -> PointerCycle? {
  guard steps.length() >= 3 && steps.length() <= 24 else { return None }
  let mut cursor = -1
  let mut extent = 0
  let mut link = false
  for i, step in steps {
    guard !step.barrier &&
      step.event is None &&
      step.stores.is_empty() &&
      step.branches == (i + 1 == steps.length()) else {
      return None
    }
    for n in step.nodes {
      match n {
        Check(a, 1 | 2 | 4 | 8 as width, false, false) => {
          guard address_terms(step, a) is Some((base, -1, _, d)) &&
            d <= 4096UL - width.to_uint64() &&
            (cursor < 0 || base == cursor) else {
            return None
          }
          cursor = base
          extent = extent.max(d.to_int() + width)
        }
        Load(p, offset, 1 | 2 | 4 | 8 as width) if p >= @ir.SLOTS &&
          step.nodes[p - @ir.SLOTS] is Check(_, span, false, false) &&
          offset >= 0 &&
          offset + width <= span => ()
        _ if pure_integer(n) => ()
        _ => return None
      }
    }
    for (slot, id) in step.writes {
      if slot != cursor {
        continue
      }
      guard !link &&
        id >= @ir.SLOTS &&
        step.nodes[id - @ir.SLOTS] is Load(_, 0, 4 | 8) else {
        return None
      }
      link = true
    }
  }
  guard link else { return None }
  let step = baseline_parts(steps, false, true)[0].step
  let mut next = -1
  for (slot, id) in step.writes {
    if slot == cursor {
      next = id
    }
  }
  guard next >= @ir.SLOTS else { return None }
  let mut dependent = false
  for n in step.nodes {
    if n is Check(a, width, _, _) {
      let base = if a == cursor || a == next {
        a
      } else if a >= @ir.SLOTS &&
        step.nodes[a - @ir.SLOTS] is Bin(Add, left, right) &&
        left >= @ir.SLOTS &&
        step.nodes[left - @ir.SLOTS] is Literal(d) &&
        d <= (extent - width).to_uint64() &&
        (right == cursor || right == next) {
        right
      } else {
        return None
      }
      if base == next {
        dependent = true
      }
    }
  }
  guard dependent else { return None }
  guard plan_cycle(step, false, checked=true) is Some(loop_body) else {
    return None
  }
  Some({ step, loop_body, cursor, next, extent, })
}

///|
/// The first iteration established a writable translation and excluded
/// code aliases. Shared callers must also hold its stripe. Keep every
/// store, reusing the pointer only when one check covers all effects.
pub fn store_cycle(
  steps : Array[@ir.Step],
  parts : Array[Fragment],
) -> (@ir.Step, Cycle)? {
  guard steps.length() > 1 else { return None }
  let mut count = 0
  for step in steps {
    if step.barrier || step.event is Some(_) {
      return None
    }
    count += step.stores.length()
  }
  guard count > 0 else { return None }
  let body = if count == 1 {
    steps
  } else {
    // The checked path chose the base (including negative offsets)
    // and the order of the stores. Reuse exactly that group. A second
    // store fragment would require another saved translation and lock.
    guard parts.any(p => p.grouped_stores && p.step.stores.length() == count) else {
      return None
    }
    parts.map(p => p.step)
  }
  let s = baseline_parts(body, false, true)[0].step
  guard s.stores.length() == count &&
    s.stores.all(w => w.address == s.stores[0].address) else {
    return None
  }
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
      Check(_, _, _, false) if !store && checked => ()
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
