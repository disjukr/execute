// SPDX-License-Identifier: MIT

///|
/// The only repeated string instruction with a single store and no
/// source cursor is STOS. Require its count check, accumulator store
/// and unmodified destinations. Keep partial 16-bit cursors scalar.
/// Only 32-bit cursors support wider elements and reverse execution.
fn fill_cursor_width(step : @ir.Step) -> Int32? {
  guard step.branches &&
    step.event is None &&
    !step.barrier &&
    step.stores is [{ address, bytes, offset: 0, value, }] &&
    (bytes == 1 || bytes == 2 || bytes == 4) &&
    address >= @ir.SLOTS &&
    step.nodes[address - @ir.SLOTS] is Check(_, size, false, true) &&
    size == bytes &&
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
  guard value == 0 || masked(value, 0, (1UL << (8 * bytes)) - 1UL) else {
    return None
  }
  for op in step.nodes {
    if op is SkipIfZero(count, after) && after == step.next {
      if count == 1 && bytes == 1 {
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
/// Cap FIRST (elements) by complete accesses within the current page.
/// MOVE_ADDRESS is the first offset. A fill has committed one element
/// already. In that case only the tail remains, and a split first
/// element cannot authorize any further stores.
fn Code::string_bound(
  c : Code,
  width : Int32,
  backwards : Int32,
  tail~ : Bool = false,
) -> Unit {
  if width > 1 {
    c.get(MOVE_ADDRESS)
    c.lit((4096 - width).to_uint64())
    c.raw(b"\x56\x0d\x00")
  }
  c.get(MOVE_ADDRESS)
  if !tail {
    c.lit(width.to_uint64())
    c.op(0x7c)
  }
  c.lit(if tail { (4096 - width).to_uint64() } else { 4096UL })
  c.get(MOVE_ADDRESS)
  c.op(0x7d)
  c.get(backwards)
  c.raw(b"\xa7\x1b")
  if width > 1 {
    c.lit(width.ctz().to_uint64())
    c.op(0x88)
  }
  c.bound_count()
}

///|
/// Store the low AX or EAX pattern at increasing physical addresses
/// after validating the full range. Finish a partial vector without
/// touching any byte after the final element.
fn Code::fill_pattern(c : Code, width : Int32) -> Unit {
  for size in [16, width] {
    c.get(TARGET)
    c.lit(size.to_uint64())
    c.raw(b"\x5a\x04\x40\x03\x40")
    c.get(MOVE_ADDRESS)
    c.value(0)
    if size == 16 {
      c.raw(if width == 2 { b"\xa7\xfd\x10" } else { b"\xa7\xfd\x11" })
      c.raw(b"\xfd\x0b\x00\x00")
    } else {
      c.mem(if width == 2 { 0x3d } else { 0x3e }, 0, 0)
    }
    c.get(MOVE_ADDRESS)
    c.lit(size.to_uint64())
    c.op(0x7c)
    c.set(MOVE_ADDRESS)
    c.get(TARGET)
    c.lit(size.to_uint64())
    c.op(0x7d)
    c.tee(TARGET)
    c.lit(size.to_uint64())
    c.raw(b"\x5a\x0d\x00\x0b\x0b")
  }
}

///|
/// Fill TARGET bytes at MOVE_ADDRESS with the low accumulator pattern.
fn Code::fill_stream(c : Code, width : Int32) -> Unit {
  if width > 1 {
    // Use memory.fill for repeated bytes (in particular zero).
    c.value(0)
    c.value(0)
    c.raw(b"\x42\x08\x86\x85")
    c.lit(if width == 2 { 0xff00UL } else { 0xffffff00UL })
    c.raw(b"\x83\x50\x45\x04\x40")
    c.fill_pattern(width)
    c.op(0x05)
  }
  c.get(MOVE_ADDRESS)
  c.value(0)
  c.op(0xa7)
  c.get(TARGET)
  c.raw(b"\xfc\x0b\x00")
  if width > 1 {
    c.op(0x0b)
  }
}

///|
/// Limit the additional stores by both page offsets. REMAINDER holds
/// DF and DI already points at the next element in that direction.
fn Code::fill_room(c : Code, width : Int32, ptr : Int32) -> Unit {
  // The segment base may move the physical boundary relative to DI.
  // For byte stores a page end is simply ~p or -DI modulo 4096.
  if width == 1 {
    c.get(REMAINDER)
    c.raw(b"\x50\x04\x40")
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
    c.op(0x05)
    c.get(ptr)
    c.lit(4095UL)
    c.op(0x83)
    c.bound_count()
    c.value(7)
    c.raw(b"\x42\x01\x7c")
    c.lit(4095UL)
    c.op(0x83)
    c.bound_count()
    c.op(0x0b)
  } else {
    c.get(ptr)
    c.lit(4095UL)
    c.op(0x83)
    c.set(MOVE_ADDRESS)
    c.string_bound(width, REMAINDER, tail=true)
    c.value(7)
    c.lit(width.to_uint64())
    c.lit(0UL - width.to_uint64())
    c.get(REMAINDER)
    c.raw(b"\xa7\x1b\x7c")
    c.lit(4095UL)
    c.op(0x83)
    c.set(MOVE_ADDRESS)
    c.string_bound(width, REMAINDER, tail=true)
  }
}

///|
/// One iteration has already committed with the ordinary check, write
/// and cursor updates. Extend only inside the very same mapping and
/// writer lifetime. Never touch or translate the following page.
fn Code::fill_tail(c : Code, step : @ir.Step, bits : Int32) -> Unit {
  let width = step.stores[0].bytes
  let ptr = c.slot(step.stores[0].address)
  c.raw(b"\x02\x40")
  c.value(1)
  c.tee(FIRST)
  c.raw(b"\x50\x0d\x00")
  c.get(ALIAS)
  c.raw(b"\x50\x45\x0d\x00")
  c.get(FUEL)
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
  c.value(@ir.REST)
  c.lit(1024UL)
  c.op(0x83)
  c.set(REMAINDER)
  if bits != 32 {
    c.get(REMAINDER)
    c.raw(b"\xa7\x0d\x00")
  }
  c.fill_room(width, ptr)
  c.get(FIRST)
  c.raw(b"\x50\x0d\x00")
  c.get(FIRST)
  if width > 1 {
    c.lit(width.ctz().to_uint64())
    c.op(0x86)
  }
  // TARGET holds the byte length. REMAINDER becomes the signed
  // cursor advance. A reverse range starts below the completed store.
  c.set(TARGET)
  c.get(REMAINDER)
  c.raw(b"\xa7\x04\x40")
  c.lit(0UL)
  c.get(TARGET)
  c.op(0x7d)
  c.tee(REMAINDER)
  c.get(ptr)
  c.op(0x7c)
  c.set(MOVE_ADDRESS)
  c.op(0x05)
  c.get(TARGET)
  c.set(REMAINDER)
  c.get(ptr)
  c.lit(width.to_uint64())
  c.op(0x7c)
  c.set(MOVE_ADDRESS)
  c.op(0x0b)
  c.fill_stream(width)
  c.value(7)
  c.get(REMAINDER)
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
