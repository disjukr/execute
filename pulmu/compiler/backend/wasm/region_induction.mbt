// SPDX-License-Identifier: MIT

///|
/// A prefix of a counted walk can stay on one private page. Probe
/// metadata only. A missing entry, a crossing or a zero-trip guard
/// must never fetch data or raise a guest exception. The bound is
/// exclusive and measured in bytes along the direction of travel.
fn Code::open_range(
  c : Code,
  plan : @optimize.RegionRange,
  fuel : Int32,
) -> Unit {
  let tags = c.epoch_global.to_int()
  c.lit(0UL)
  c.set(RANGE_ROOM)
  c.raw(b"\x02\x40")
  c.get(FUEL)
  c.lit(fuel.to_uint64())
  c.raw(b"\x54\x0d\x00")
  if !c.low_index() {
    c.with_index(0x23, tags)
    c.raw(b"\x45\x0d\x00")
  }
  c.lit(plan.offset)
  for (reg, scale) in plan.terms {
    c.value(reg)
    if scale != 1UL {
      c.lit(scale)
      c.op(0x7e)
    }
    c.op(0x7c)
  }
  if plan.narrow {
    c.raw(b"\xa7\xad")
  }
  c.set(MOVE_ADDRESS)
  if c.low_index() {
    c.indexed_span(plan.width, TARGET)
  } else {
    c.get(MOVE_ADDRESS)
    c.lit(4095UL)
    c.op(0x83)
    c.lit((4096 - plan.width).to_uint64())
    c.raw(b"\x56\x0d\x00")
    c.cached_frame(
      RUNTIME_TAGS,
      TARGET,
      Some(1),
      lease_tags=Some(tags),
      address=MOVE_ADDRESS,
    )
    c.tee(TARGET)
    c.lit(4095UL)
    c.raw(b"\x83\x50\x45\x0d\x00")
    c.get(TARGET)
    c.get(MOVE_ADDRESS)
    c.lit(4095UL)
    c.raw(b"\x83\x7c")
  }
  c.set(RANGE_ADDRESS)
  if plan.stride > 0 {
    c.lit((4097 - plan.width).to_uint64())
  }
  c.get(MOVE_ADDRESS)
  c.lit(4095UL)
  c.op(0x83)
  if plan.stride > 0 {
    c.op(0x7d)
  } else {
    c.lit(1UL)
    c.op(0x7c)
  }
  c.set(RANGE_ROOM)
  c.op(0x0b)
}

///|
/// Each completed trip consumes exactly one slot. Nothing assumes
/// that the guest's end comparison will allow another trip. On a
/// revoked lease or an exhausted page resume the original address
/// expression and checked load for the rest of this activation.
fn Code::range_read(
  c : Code,
  s : @ir.Step,
  plan : @optimize.RegionRange,
  depth : Int32,
) -> Int32 {
  let check = plan.pointer - @ir.SLOTS
  guard s.nodes[check] is Check(a, _, _, _) else { return 0 }
  c.publish_word()
  c.pinned = false
  c.raw(b"\x02\x40\x02\x40")
  c.with_index(0x23, c.epoch_global.to_int())
  c.op(0x45)
  c.get(RANGE_ROOM)
  c.lit(0UL)
  c.raw(b"\x57\x72\x0d\x00")
  c.get(RANGE_ADDRESS)
  c.mem([0x31, 0x33, 0x35, 0x29][plan.width.ctz()], 0, 0)
  c.set(c.slot(plan.pointer + 1))
  c.get(RANGE_ADDRESS)
  c.lit(plan.stride.to_int64().reinterpret_as_uint64())
  c.op(0x7c)
  c.set(RANGE_ADDRESS)
  c.get(RANGE_ROOM)
  c.lit(plan.stride.abs().to_uint64())
  c.op(0x7d)
  c.set(RANGE_ROOM)
  c.raw(b"\x0c\x01\x0b")
  c.lit(0UL)
  c.set(RANGE_ROOM)
  for i in 0..<check {
    if !(s.nodes[i] is Literal(_)) && !(c.stack is Some(uses) && uses[i] == 1) {
      c.node(s.nodes[i], depth + 1, @ir.SLOTS + i)
      c.set(c.slot(@ir.SLOTS + i))
    }
  }
  c.move_call(a, plan.width, None, plan.pointer + 1, depth + 1)
  c.op(0x0b)
  c.range_reads += 1
  check + 2
}
