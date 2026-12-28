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
    c.range_pointer(plan.width, 1)
  }
  c.set(RANGE_ADDRESS)
  c.range_limit(plan, MOVE_ADDRESS)
  c.op(0x0b)
}

///|
/// A lease may certify a read, write or both. Never accept a tag
/// collision, an executable alias or a page-crossing operand.
fn Code::range_pointer(c : Code, width : Int32, rights : Int32) -> Unit {
  c.get(MOVE_ADDRESS)
  c.lit(4095UL)
  c.op(0x83)
  c.lit((4096 - width).to_uint64())
  c.raw(b"\x56\x0d\x00")
  c.cached_frame(
    RUNTIME_TAGS,
    TARGET,
    Some(rights),
    lease_tags=Some(c.epoch_global.to_int()),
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

///|
/// Number of byte positions on this page up to the last valid start,
/// including the current one. The first width check has succeeded.
fn Code::range_bytes(
  c : Code,
  width : Int32,
  stride : Int32,
  address : Int32,
) -> Unit {
  if stride > 0 {
    c.lit((4097 - width).to_uint64())
  }
  c.get(address)
  c.lit(4095UL)
  c.op(0x83)
  if stride > 0 {
    c.op(0x7d)
  } else {
    c.lit(1UL)
    c.op(0x7c)
  }
}

///|
fn Code::range_limit(
  c : Code,
  plan : @optimize.RegionRange,
  address : Int32,
) -> Unit {
  c.range_bytes(plan.width, plan.stride, address)
  c.set(RANGE_ROOM)
}

///|
fn Code::range_next(c : Code, stride : Int32) -> Unit {
  c.get(RANGE_ADDRESS)
  c.lit(stride.to_int64().reinterpret_as_uint64())
  c.op(0x7c)
  c.set(RANGE_ADDRESS)
  c.get(RANGE_ROOM)
  c.lit(stride.abs().to_uint64())
  c.op(0x7d)
  c.set(RANGE_ROOM)
}

///|
/// Consume a prefix with no observable exit. Reserve one entire trip
/// for the ordinary path. Its first load has already occurred and is
/// passed directly to that path, including on a side exit or stale code.
fn Code::scan_range(
  c : Code,
  plan : @optimize.RegionRange,
  run : @optimize.RangeScan,
) -> Unit {
  let saved = c.constants
  let stack = c.stack
  c.raw(b"\x02\x40\x03\x40")
  // The companion local of a Check holds the page's stripe. Pure
  // nodes consume only the value locals, so the stripe stays live.
  c.get(c.slot(plan.pointer) + 1)
  c.lit(0xffffffffffffffffUL)
  c.raw(b"\x51\x04\x7e")
  c.get(RANGE_ADDRESS)
  c.mem([0x31, 0x33, 0x35, 0x29][plan.width.ctz()], 0, 0)
  c.op(0x05)
  c.get(RANGE_ADDRESS)
  c.set(c.slot(plan.pointer))
  c.sample_load(plan.pointer, 0, plan.width)
  c.op(0x0b)
  c.set(PARAM)
  c.constants = Some(run.body.nodes)
  c.stack = None
  c.get(FUEL)
  c.lit((2 * run.fuel).to_uint64())
  c.op(0x54)
  c.get(RANGE_ROOM)
  c.lit(plan.stride.abs().to_uint64())
  c.raw(b"\x58\x72\x0d\x01")
  for i, n in run.body.nodes {
    if !(n is (Literal(_) | CodeAddress(_))) {
      let id = @ir.SLOTS + i
      c.node(n, 0, id)
      c.set(c.slot(id))
    }
  }
  c.value(run.leave)
  c.raw(b"\x50\x45\x0d\x01")
  // Every branch matched. Check the same crossings, in order. If
  // code changes, remember exactly which edge has to stop the guest.
  for ordinal in run.polls {
    c.raw(b"\x23\x00\xfe\x11\x03\x00")
    c.get(EPOCH)
    c.raw(b"\x52\x04\x40")
    c.lit(ordinal.to_uint64())
    c.set(RANGE_FAILED)
    c.raw(b"\x0c\x02\x0b")
  }
  c.assign(run.body.writes)
  c.retire(run.fuel)
  c.range_next(plan.stride)
  c.raw(b"\x0c\x00\x0b\x0b")
  c.constants = saved
  c.stack = stack
  c.get(PARAM)
  c.range_scans += 1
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
  fn address() -> Unit {
    for i in 0..<check {
      if !(s.nodes[i] is Literal(_)) && !(c.stack is Some(uses) && uses[i] == 1) {
        c.node(s.nodes[i], depth + 1, @ir.SLOTS + i)
        c.set(c.slot(@ir.SLOTS + i))
      }
    }
  }
  if plan.scan is Some(run) && (run.polls.is_empty() || c.epoch_global) {
    // The first checked read is at the original fault site. Within
    // this prefix no service or page transition can change a mapping.
    // Reuse its translation, sampling each shared read independently.
    c.get(RANGE_ROOM)
    c.raw(b"\x50\x04\x40")
    address()
    c.node(s.nodes[check], depth + 1, plan.pointer)
    c.set(RANGE_ADDRESS)
    c.range_limit(plan, RANGE_ADDRESS)
    c.op(0x05)
    c.lit(0xffffffffffffffffUL)
    c.set(c.slot(plan.pointer) + 1)
    c.op(0x0b)
    c.scan_range(plan, run)
    c.set(c.slot(plan.pointer + 1))
    // The last trip either leaves or consumes the remaining page or
    // instruction budget. A new prefix always rechecks its first read.
    c.lit(0UL)
    c.set(RANGE_ROOM)
    c.range_reads += 1
    return check + 2
  }
  c.raw(b"\x02\x40\x02\x40")
  c.with_index(0x23, c.epoch_global.to_int())
  c.op(0x45)
  c.get(RANGE_ROOM)
  c.lit(0UL)
  c.raw(b"\x57\x72\x0d\x00")
  c.get(RANGE_ADDRESS)
  c.mem([0x31, 0x33, 0x35, 0x29][plan.width.ctz()], 0, 0)
  c.set(c.slot(plan.pointer + 1))
  c.range_next(plan.stride)
  c.raw(b"\x0c\x01\x0b")
  c.lit(0UL)
  c.set(RANGE_ROOM)
  address()
  if c.outline {
    c.move_call(a, plan.width, None, plan.pointer + 1, depth + 1)
  } else {
    c.node(s.nodes[check], depth + 1, plan.pointer)
    c.set(c.slot(plan.pointer))
    c.sample_load(plan.pointer, 0, plan.width)
    c.set(c.slot(plan.pointer + 1))
  }
  c.op(0x0b)
  c.range_reads += 1
  check + 2
}
