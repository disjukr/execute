// SPDX-License-Identifier: MIT

///|
/// The only repeated string instruction with a single store and no
/// source cursor is STOS. Require its explicit count check, AL store
/// and unmodified destinations. A 16-bit cursor has partial writes.
fn byte_fill_width(step : @ir.Step) -> Int32? {
  guard step.branches &&
    step.event is None &&
    !step.barrier &&
    step.stores is [{ address, bytes: 1, offset: 0, value, }] &&
    address >= @ir.SLOTS &&
    step.nodes[address - @ir.SLOTS] is Check(_, 1, false, true) &&
    step.writes.length() == 3 &&
    step.writes.any(w => w.0 == 1) &&
    step.writes.any(w => w.0 == 7) &&
    step.writes.any(w => w.0 == @ir.PC) else {
    return None
  }
  fn masked(id : Int32, reg : Int32, mask : UInt64) -> Bool {
    id >= @ir.SLOTS &&
    step.nodes[id - @ir.SLOTS] is Bin(And, r, k) &&
    r == reg &&
    k >= @ir.SLOTS &&
    step.nodes[k - @ir.SLOTS] is Literal(m) &&
    m == mask
  }
  guard value == 0 || masked(value, 0, 255UL) else { return None }
  for op in step.nodes {
    if op is SkipIfZero(count, after) && after == step.next {
      if count == 1 {
        return Some(64)
      }
      if masked(count, 1, 0xffffffffUL) {
        return Some(32)
      }
    }
  }
  None
}

///|
/// Cap the remaining element count (FIRST) by the bound on the stack.
fn Code::bound_count(c : Code) -> Unit {
  c.tee(TARGET)
  c.get(FIRST)
  c.get(TARGET)
  c.get(FIRST)
  c.raw(b"\x54\x1b")
  c.set(FIRST)
}

///|
/// One iteration has already committed with the ordinary check, write
/// and cursor updates. Extend only inside the very same mapping and
/// writer lifetime. Never touch or translate the following page.
fn Code::fill_tail(c : Code, step : @ir.Step, bits : Int32) -> Unit {
  let ptr = c.slot(step.stores[0].address)
  c.raw(b"\x02\x40")
  c.get(ALIAS)
  c.raw(b"\x50\x45\x0d\x00")
  c.value(1)
  c.tee(FIRST)
  c.raw(b"\x50\x0d\x00")
  c.value(@ir.REST)
  c.lit(1024UL)
  c.raw(b"\x83\x50\x45\x0d\x00")
  c.get(FUEL)
  c.bound_count()
  // Limit by both offsets. An ES bias can make the translated page
  // end before or after the guest cursor wraps.
  c.get(ptr)
  c.lit(4095UL)
  c.op(0x85)
  c.lit(4095UL)
  c.op(0x83)
  c.bound_count()
  c.lit(0UL)
  c.value(7)
  c.op(0x7d)
  c.lit(4095UL)
  c.op(0x83)
  c.bound_count()
  if c.batch {
    c.get(ACQUIRED_FUEL)
    c.get(FUEL)
    c.op(0x7d)
    c.tee(TARGET)
    c.lit(@ir.PUBLISH_INTERVAL)
    c.raw(b"\x5a\x0d\x00")
    c.lit(@ir.PUBLISH_INTERVAL)
    c.get(TARGET)
    c.op(0x7d)
    c.bound_count()
  } else if c.shared {
    c.lit(@ir.PUBLISH_INTERVAL - 1UL)
    c.bound_count()
  }
  c.get(FIRST)
  c.raw(b"\x50\x0d\x00")
  c.get(ptr)
  c.lit(1UL)
  c.op(0x7c)
  c.value(0)
  c.op(0xa7)
  c.get(FIRST)
  c.raw(b"\xfc\x0b\x00")
  c.value(7)
  c.get(FIRST)
  c.op(0x7c)
  if bits == 32 {
    c.raw(b"\xa7\xad")
  }
  c.set(VALUE + 7)
  c.get(FUEL)
  c.get(FIRST)
  c.op(0x7d)
  c.set(FUEL)
  c.value(1)
  c.get(FIRST)
  c.op(0x7d)
  c.tee(VALUE + 1)
  c.raw(b"\x50\x04\x40")
  c.address(step.next)
  c.set(VALUE + @ir.PC)
  c.raw(b"\x0b\x0b")
}
