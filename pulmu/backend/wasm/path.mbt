// SPDX-License-Identifier: MIT

///|
/// A miss leaves PC, flags, registers and fuel untouched for this trip.
/// A successful exit re-enters the checked region dispatcher. This also
/// handles indirect exits to guarded blocks and unmapped destinations.
fn Code::integer_path(
  c : Code,
  path : @optimize.IntegerPath,
  depth : Int32,
  epoch : UInt64?,
) -> Unit {
  let s = path.step
  let checked = !path.guards.is_empty() ||
    s.nodes.any(n => n is TrapIf(_, 18))
  let cycle = if path.repeats && !checked {
    @optimize.cycle(s)
  } else {
    None
  }
  // Unconditional loops may keep only their loop-carried values live.
  // When a guard could fail on the next trip, commit the entire state.
  let repeat = path.repeats && cycle is None
  c.raw(b"\x02\x40")
  if repeat {
    c.raw(b"\x03\x40")
  }
  let levels = 1 + repeat.to_int()
  c.get(FUEL)
  c.lit(path.count.to_uint64())
  c.op(0x54)
  c.with_index(0x0d, levels - 1)
  if !checked {
    c.step(s, depth + levels, path.count, cycle~)
  } else {
    c.constants = Some(s.nodes)
    for i, node in s.nodes {
      if node is (Literal(_) | CodeAddress(_)) {
        continue
      }
      if node is TrapIf(cond, 18) {
        // Like a missed profile guard, an invalid near target must
        // restart this trip before reporting the precise fault.
        c.value(cond)
        c.raw(b"\x50\x45")
        c.with_index(0x0d, levels - 1)
        continue
      }
      let id = @ir.SLOTS + i
      c.node(node, 0, id)
      c.set(c.slot(id))
    }
    for (id, pc) in path.guards {
      c.value(id)
      c.address(pc)
      c.op(0x52)
      c.with_index(0x0d, levels - 1)
    }
    c.assign(s.writes)
    c.retire(path.count)
    c.constants = None
  }
  if repeat {
    c.yield_if_spent(depth + levels)
    c.value(@ir.PC)
    c.address(s.pc)
    c.raw(b"\x51\x0d\x00\x0b")
  }
  // One label is still open around the regular head. The outer
  // dispatch loop checks both the remaining budget and the actual PC.
  c.path_exit(s.pc, depth + 1, epoch)
  c.op(0x0b)
}
