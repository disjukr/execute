// SPDX-License-Identifier: MIT

///|
/// Enter the regular block on a miss, a split span or an executable
/// alias. No callback after taking the stripe. The caller has reserved
/// the budget for every instruction, including the terminal transfer.
/// Leave one open label around the slow path.
fn Code::mixed(c : Code, plan : @optimize.Mixed, count : Int32) -> Unit {
  let s = plan.step
  c.raw(b"\x02\x40\x02\x40")
  c.value(plan.base)
  if plan.low != 0UL {
    c.lit(plan.low)
    c.op(0x7c)
  }
  c.tee(TARGET)
  c.lit(4095UL)
  c.op(0x83)
  c.tee(SAVED_PTR)
  c.lit((4096 - plan.extent).to_uint64())
  c.raw(b"\x56\x0d\x00")
  c.get(FRAME)
  c.get(TARGET)
  c.lit(0xfffffffffffff000UL)
  c.op(0x83)
  c.raw(b"\x42\x03\x84\x10")
  c.probe_calls.push(c.bytes.length())
  c.op(0)
  c.tee(FIRST)
  c.lit(4095UL)
  c.raw(b"\x83\x50\x45\x0d\x00")
  c.stripe(FRAME, FIRST)
  c.set(LOCK_LOW)
  c.spin(LOCK_LOW)
  c.constants = Some(s.nodes)
  // All nodes before the single Check compute its guest address.
  // We already have the host page and the checked byte offset.
  let mut checked = false
  for i, node in s.nodes {
    let id = @ir.SLOTS + i
    match node {
      Literal(_) | CodeAddress(_) => continue
      Check(_, _, _, _) => {
        checked = true
        c.get(FIRST)
        c.get(SAVED_PTR)
        c.op(0x7c)
      }
      _ if !checked => continue
      Load(ptr, offset, bytes) => c.scalar_load(ptr, offset, bytes)
      _ => c.node(node, 0, id)
    }
    c.set(c.slot(id))
  }
  for store in s.stores {
    c.store(store)
  }
  c.unlock(LOCK_LOW)
  c.assign(s.writes)
  c.retire(count)
  c.constants = None
  c.raw(b"\x0c\x01\x0b")
}
