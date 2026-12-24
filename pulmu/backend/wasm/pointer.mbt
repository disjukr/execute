// SPDX-License-Identifier: MIT

///|
fn Code::check_record(
  c : Code,
  base : Int32,
  extent : Int32,
  depth : Int32,
) -> Unit {
  c.value(base)
  c.get(SAVED_PTR)
  c.op(0x7d)
  c.lit((4096 - extent).to_uint64())
  c.op(0x56)
  c.with_index(0x0d, depth)
}

///|
/// The ordinary iteration established the last readable page. Reuse
/// its translation while a pointer walk remains on that page. An
/// untrusted pointer can select an offset only after the unsigned
/// range check. Checkpoint only loop-carried values. Other results
/// are computed at the end of the sample, once the entire read-only
/// interval has been validated. Discard every speculative iteration
/// on a range or generation failure, including its fuel charges.
fn Code::pointer_cycle(
  c : Code,
  plan : @optimize.PointerCycle,
  count : Int32,
) -> Unit {
  let s = plan.step
  let body = plan.loop_body
  let saved = c.slot(@ir.SLOTS + s.nodes.length())
  c.raw(b"\x02\x40")
  // Back off on irregular walks. A fresh local is zero, so this
  // unsigned subtraction wraps on the first nonempty iteration.
  c.get(WALK_RETRY)
  c.get(FUEL)
  c.op(0x7d)
  c.lit((count * 32).to_uint64())
  c.raw(b"\x54\x0d\x00")
  c.value(@ir.PC)
  c.address(s.pc)
  c.raw(b"\x52\x0d\x00")
  c.get(FUEL)
  c.lit(count.to_uint64())
  c.raw(b"\x54\x0d\x00")
  c.raw(b"\x02\x40")
  c.get(BASE)
  c.raw(b"\x50\x0d\x00")
  c.get(BASE)
  c.lit(4095UL)
  c.op(0x7d)
  c.set(SAVED_PTR)
  c.check_record(plan.cursor, plan.extent, 0)
  c.get(READ_WORD)
  c.start_generation(LOCK_LOW, STAMP)
  c.get(FUEL)
  c.set(ACQUIRED_FUEL)
  c.loop_limit(count)
  for i, pair in body.carry {
    c.value(pair.0)
    c.set(saved + i)
  }
  c.raw(b"\x02\x40\x03\x40")
  c.constants = Some(s.nodes)
  for i, node in s.nodes {
    let id = @ir.SLOTS + i
    if !body.early[id] {
      continue
    }
    match node {
      Literal(_) | CodeAddress(_) => continue
      Check(a, _, _, _) => {
        c.value(a)
        c.get(DATA)
        c.op(0x7c)
      }
      Load(ptr, offset, bytes) => c.scalar_load(ptr, offset, bytes)
      _ => c.node(node, 0, id)
    }
    c.set(c.slot(id))
    if id == plan.next {
      c.check_record(id, plan.extent, 1)
    }
  }
  c.retire(count)
  c.value(body.target)
  c.address(s.pc)
  c.op(0x51)
  c.get(FUEL)
  c.get(LOOP_LIMIT)
  c.raw(b"\x5a\x71\x04\x40")
  c.assign(body.carry)
  c.raw(b"\x0c\x01\x0b\x0b")
  c.end_sample()
  c.raw(b"\x45\x0d\x00")
  c.exit_values(s, body.early, 0)
  c.assign(s.writes)
  c.raw(b"\x0c\x02\x0b")
  for i, pair in body.carry {
    c.get(saved + i)
    c.set(c.slot(pair.0))
  }
  c.get(ACQUIRED_FUEL)
  c.set(FUEL)
  c.op(0x0b)
  c.get(FUEL)
  c.set(WALK_RETRY)
  c.op(0x0b)
  c.constants = None
}
