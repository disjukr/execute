// SPDX-License-Identifier: MIT

///|
/// Only a complete legacy repeat instruction on its own backedge.
/// Check the original bytes before schedules or masks simplify its IR.
fn repeat_move32(image : @ir.Image, b : @cfg.Block) -> (Int32, Int32)? {
  guard !image.long_mode &&
    b.steps is [s] &&
    s.branches &&
    !s.barrier &&
    s.stores.length() == 1 &&
    s.writes.length() == 4 &&
    b.successors.contains(b.pc) &&
    b.pc - image.base < image.code.length().to_uint64() else {
    return None
  }
  let ins = @x86.decode(
    image.code,
    (b.pc - image.base).to_int(),
    long_mode=false,
  ) catch {
    _ => return None
  }
  guard ins.op is StringOp(Movs, 32, DS, rep) &&
    rep != 0 &&
    ins.bits is (8 | 16 | 32) &&
    !ins.locked &&
    ((b.pc + ins.len.to_uint64()) & 0xffffffffUL) == s.next else {
    return None
  }
  let width = ins.bits / 8
  let store = s.stores[0]
  guard store.bytes == width &&
    store.offset == 0 &&
    store.address >= @ir.SLOTS &&
    s.nodes[store.address - @ir.SLOTS] is Check(_, w, false, true) &&
    w == width else {
    return None
  }
  for i, node in s.nodes {
    if node is Check(_, n, false, false) && n == width {
      return Some((width, @ir.SLOTS + i))
    }
  }
  None
}

///|
/// A cursor is a 32-bit offset even if the incoming slot contains
/// upper bits. The whole first element must fit on the page, including
/// when the cursor will decrease after the load or store. FIRST counts
/// complete elements, not bytes.
fn Code::string_page32(
  c : Code,
  reg : Int32,
  ptr : Int32,
  width : Int32,
  backwards : Int32,
) -> Unit {
  c.value(reg)
  c.raw(b"\xa7\xad")
  c.set(MOVE_ADDRESS)
  c.low_frame(c.epoch_global.to_int() + 1, TARGET, 0, address=MOVE_ADDRESS)
  c.get(MOVE_ADDRESS)
  c.lit(4095UL)
  c.op(0x83)
  c.tee(MOVE_ADDRESS)
  c.op(0x7c)
  c.set(ptr)
  c.string_bound(width, backwards)
}

///|
/// Overlapping elements must be read completely before their store.
fn Code::copy_elements(
  c : Code,
  width : Int32,
  src : Int32,
  dst : Int32,
  backwards : Int32,
  stride : Int32,
  offset : Int32,
) -> Unit {
  // The first and final element addresses are already checked.
  // A negative stride underflows after offset zero, ending this loop.
  c.lit(0UL - width.to_uint64())
  c.lit(width.to_uint64())
  c.get(backwards)
  c.raw(b"\xa7\x1b")
  c.set(stride)
  c.get(MOVE_ADDRESS)
  c.lit(width.to_uint64())
  c.op(0x7d)
  c.lit(0UL)
  c.get(backwards)
  c.raw(b"\xa7\x1b")
  c.set(offset)
  c.raw(b"\x03\x40")
  c.get(dst)
  c.get(offset)
  c.op(0x7c)
  c.get(src)
  c.get(offset)
  c.op(0x7c)
  c.mem(0x31 + 2 * width.ctz(), 0, 0)
  c.mem(0x3c + width.ctz(), 0, 0)
  c.get(offset)
  c.get(stride)
  c.op(0x7c)
  c.tee(offset)
  c.get(MOVE_ADDRESS)
  c.raw(b"\x54\x0d\x00\x0b")
}

///|
/// A gap d of at least one element makes every source byte i >= d
/// come from the completed store of byte i - d. This holds even if d
/// is not a multiple of the element width. Start with the original d
/// bytes. After each copy, twice the distance is available from that
/// same end of the source. The last copy can be shorter.
fn Code::copy_pattern(
  c : Code,
  src : Int32,
  dst : Int32,
  distance : Int32,
  backwards : Int32,
  left : Int32,
  size : Int32,
) -> Unit {
  c.get(MOVE_ADDRESS)
  c.set(left)
  c.raw(b"\x03\x40")
  c.get(distance)
  c.get(left)
  c.get(distance)
  c.get(left)
  c.raw(b"\x54\x1b")
  c.set(size)
  // Forward starts at the next destination byte and copies from
  // the beginning. Reverse copies from the end towards low memory.
  c.get(backwards)
  c.raw(b"\xa7\x04\x40")
  c.get(dst)
  c.get(left)
  c.op(0x7c)
  c.get(size)
  c.op(0x7d)
  c.get(src)
  c.get(MOVE_ADDRESS)
  c.op(0x7c)
  c.get(size)
  c.op(0x7d)
  c.get(size)
  c.raw(b"\xfc\x0a\x00\x00\x05")
  c.get(dst)
  c.get(MOVE_ADDRESS)
  c.op(0x7c)
  c.get(left)
  c.op(0x7d)
  c.get(src)
  c.get(size)
  c.raw(b"\xfc\x0a\x00\x00\x0b")
  c.get(distance)
  c.lit(1UL)
  c.op(0x86)
  c.set(distance)
  c.get(left)
  c.get(size)
  c.op(0x7d)
  c.tee(left)
  c.raw(b"\x50\x45\x0d\x00\x0b")
}

///|
/// A short positive distance in the direction of travel means a later
/// load must see the *new* bytes. Compare physical addresses including
/// aliases. The entire range stays protected through the last store.
fn Code::copy_stream(
  c : Code,
  width : Int32,
  src : Int32,
  dst : Int32,
  distance : Int32,
  backwards : Int32,
  left : Int32,
  size : Int32,
) -> Unit {
  c.get(src)
  c.get(dst)
  c.op(0x7d)
  c.get(dst)
  c.get(src)
  c.op(0x7d)
  c.get(backwards)
  c.raw(b"\xa7\x1b")
  c.tee(distance)
  c.get(MOVE_ADDRESS)
  c.op(0x5a)
  c.get(distance)
  c.raw(b"\x50\x72\x04\x40")
  c.get(dst)
  c.get(src)
  c.get(MOVE_ADDRESS)
  c.raw(b"\xfc\x0a\x00\x00\x05")
  if width > 1 {
    c.get(distance)
    c.lit(width.to_uint64())
    c.raw(b"\x54\x04\x40")
    c.copy_elements(width, src, dst, backwards, left, size)
    c.op(0x05)
  }
  c.copy_pattern(src, dst, distance, backwards, left, size)
  if width > 1 {
    c.op(0x0b)
  }
  c.op(0x0b)
}

///|
/// Turn FIRST elements into a byte length and a signed cursor advance.
/// The streams always receive the lowest physical address of the range.
fn Code::string_span(
  c : Code,
  width : Int32,
  pointers : Array[Int32],
  backwards : Int32,
  delta : Int32,
) -> Unit {
  let shift = width.ctz()
  c.get(FIRST)
  if shift > 0 {
    c.lit(shift.to_uint64())
    c.op(0x86)
  }
  c.tee(MOVE_ADDRESS)
  c.set(delta)
  c.get(backwards)
  c.raw(b"\xa7\x04\x40")
  c.lit(0UL)
  c.get(MOVE_ADDRESS)
  c.op(0x7d)
  c.set(delta)
  for ptr in pointers {
    c.get(ptr)
    c.get(delta)
    c.op(0x7c)
    c.lit(width.to_uint64())
    c.op(0x7c)
    c.set(ptr)
  }
  c.op(0x0b)
}

///|
/// Copy complete elements starting at a legacy REP instruction. The
/// private branch validates both streams up front. If that probe fails,
/// retain both translations from one committed scalar iteration.
fn Code::repeat_move32(
  c : Code,
  step : @ir.Step,
  width : Int32,
  read : Int32,
  depth : Int32,
) -> Unit {
  // Keep these locals distinct from the two embedded scalar checks.
  let base = @ir.SLOTS + step.nodes.length()
  let src = c.slot(base)
  let dst = c.slot(base + 1)
  let backwards = c.slot(base + 2)
  let delta = c.slot(base + 3)
  let locked = c.slot(base + 4)
  let distance = c.slot(base + 5)

  fn begin_chunk() -> Unit {
    c.guard_segments((1 << 3) | 1, fallback=true) // DS and ES
    c.value(@ir.REST)
    c.lit(1024UL)
    c.op(0x83)
    c.set(backwards)
    c.value(1)
    c.raw(b"\xa7\xad")
    c.tee(FIRST)
    c.raw(b"\x50\x0d\x00")
    c.get(FUEL)
    c.bound_count()
    c.lit(@ir.PUBLISH_INTERVAL)
    c.bound_count()
  }
  // Outer to inner labels are done, ready to copy and scalar restart.
  c.raw(b"\x02\x40\x02\x40\x02\x40")
  c.indexed_guard()
  begin_chunk()
  c.string_page32(6, src, width, backwards)
  c.string_page32(7, dst, width, backwards)
  c.get(FIRST)
  c.raw(b"\x50\x0d\x00")
  c.lit(0UL)
  c.set(locked)
  c.raw(b"\x0c\x01\x0b")

  // Keep the physical pointers from the two Check nodes available
  // after the scalar step. An outlined move returns the value alone.
  let outline = c.outline
  c.outline = false
  c.step(step, depth + 2, 1)
  c.outline = outline
  if c.shared {
    c.raw(b"\x02\x40")
    begin_chunk()
    // The completed scalar step translated both operands. Exclude
    // a split and every later byte outside either mapping.
    for ptr in [src, dst] {
      c.get(c.slot(if ptr == src { read } else { step.stores[0].address }))
      c.tee(ptr)
      c.lit(4095UL)
      c.op(0x83)
      c.set(MOVE_ADDRESS)
      c.string_bound(width, backwards, tail=true)
    }
    c.get(FIRST)
    c.raw(b"\x50\x0d\x00")
    c.lit(0UL - width.to_uint64())
    c.lit(width.to_uint64())
    c.get(backwards)
    c.raw(b"\xa7\x1b")
    c.set(delta)
    for ptr in [src, dst] {
      c.get(ptr)
      c.get(delta)
      c.op(0x7c)
      c.set(ptr)
    }
    c.lit(1UL)
    c.set(locked)
    c.raw(b"\x0c\x01\x0b")
  }
  c.raw(b"\x0c\x01\x0b")
  c.string_span(width, [src, dst], backwards, delta)
  // Drop a previous batch before taking the sorted physical pair.
  // No service, exit or further probe is allowed while it is held.
  c.publish_word()
  if c.shared {
    c.get(locked)
    c.raw(b"\xa7\x04\x40")
    c.acquire_pair(src, dst)
    c.op(0x0b)
  }
  c.copy_stream(
    width,
    src,
    dst,
    distance,
    backwards,
    c.slot(base + 6),
    c.slot(base + 7),
  )
  if c.shared {
    c.get(locked)
    c.raw(b"\xa7\x04\x40")
    c.release_pair()
    c.op(0x0b)
  }
  for reg in [6, 7] {
    c.value(reg)
    c.get(delta)
    c.raw(b"\x7c\xa7\xad")
    c.set(VALUE + reg)
  }
  c.get(FUEL)
  c.get(FIRST)
  c.op(0x7d)
  c.set(FUEL)
  c.value(1)
  c.get(FIRST)
  c.raw(b"\x7d\xa7\xad")
  c.tee(VALUE + 1)
  c.raw(b"\x50\x04\x40")
  c.address(step.next)
  c.set(VALUE + @ir.PC)
  c.raw(b"\x0b\x0b")
}
