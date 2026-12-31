// SPDX-License-Identifier: MIT

///|
/// A failed probe branches to the untouched header. All memory reads
/// precede the optional store, including for aliased virtual mappings.
/// The backedge alone commits and consumes its exact path length.
fn Code::branch_trip(c : Code, plan : @optimize.BranchTrip) -> Unit {
  let step = plan.step
  let prior = c.typed
  c.publish_word()
  c.raw(b"\x02\x40")
  c.get(FUEL)
  c.lit(plan.budget.to_uint64())
  c.raw(b"\x54\x0d\x00")
  c.guard_segments(plan.segments, fallback=true)
  c.indexed_guard()
  c.get(FUEL)
  c.set(ACQUIRED_FUEL)
  c.loop_limit(plan.budget)
  c.raw(b"\x03\x40\x02\x40")
  c.constants = Some(step.nodes)
  // Predicates, captures and counters are additional uses outside
  // the compacted step. Keep them out of single-use expression trees.
  c.stack = stack_values(step)
  if c.stack is Some(uses) {
    fn pin(id : Int32) -> Unit {
      if id >= @ir.SLOTS {
        uses[id - @ir.SLOTS] = -1
      }
    }
    pin(plan.repeat)
    pin(plan.debit)
    for (_, id) in plan.votes {
      pin(id)
    }
    if plan.flags is Some(flags) {
      for id in flags.capture {
        pin(id)
      }
    }
    let words = TypedLocals::new(reals=false)
    c.typed = Some(words)
    words.start(step, uses, None)
  }
  for i, node in step.nodes {
    let id = @ir.SLOTS + i
    if (plan.flags is Some(flags) && !flags.early[id]) ||
      (c.stack is Some(uses) && uses[i] == 1) {
      continue
    }
    match node {
      Literal(_) | CodeAddress(_) => continue
      Check(addr, width, _, _) => {
        c.value(addr)
        c.set(MOVE_ADDRESS)
        c.indexed_pointer(width, TARGET)
      }
      Load(pointer, _, width) => {
        c.value(pointer)
        c.mem(loop_load(width), 0, 0)
      }
      _ => {
        if c.save_word(i) {
          continue
        }
        c.node(node, 0, id)
      }
    }
    c.set(c.slot(id))
  }
  c.value(plan.repeat)
  c.raw(b"\x50\x0d\x00")
  for store in step.stores {
    c.value(store.address)
    c.value(store.value)
    c.mem(
      match store.bytes {
        1 => 0x3c
        2 => 0x3d
        _ => 0x3e
      },
      0,
      0,
    )
  }
  for (index, value) in plan.votes {
    let id = c.imported_globals() + index
    c.with_index(0x23, id)
    c.value(value)
    c.op(0x7c)
    c.with_index(0x24, id)
  }
  c.get(FUEL)
  c.value(plan.debit)
  c.op(0x7d)
  c.set(FUEL)
  if plan.flags is Some(flags) {
    for i, id in flags.capture {
      c.value(id)
      c.set(FLAG_COPY + i)
    }
    c.assign(flags.live)
  } else {
    c.assign(step.writes)
  }
  c.typed = prior
  c.stack = None
  c.constants = None
  c.get(FUEL)
  c.get(LOOP_LIMIT)
  c.raw(b"\x5a\x0d\x01\x0b\x0b")
  // A miss during the first attempt preserves the incoming flag tag.
  // A later miss recovers only the last successfully committed latch.
  if plan.flags is Some(flags) {
    c.get(FUEL)
    c.get(ACQUIRED_FUEL)
    c.raw(b"\x52\x04\x40")
    c.flag_values(flags.recover, FLAG_COPY)
    c.op(0x0b)
  }
  c.op(0x0b)
}
