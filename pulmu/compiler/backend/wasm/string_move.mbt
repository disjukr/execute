// SPDX-License-Identifier: MIT

///|
/// Only a complete legacy repeat instruction on its own backedge.
/// Check the original bytes before schedules or masks simplify its IR.
fn repeat_move32(image : @ir.Image, b : @cfg.Block) -> Int32? {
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
  Some(ins.bits / 8)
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
  if width > 1 {
    c.get(MOVE_ADDRESS)
    c.lit((4096 - width).to_uint64())
    c.raw(b"\x56\x0d\x00")
  }
  // Reverse room includes the current element. The forward limit
  // also stops at a wrapping 32-bit cursor, a page-aligned boundary.
  c.get(MOVE_ADDRESS)
  c.lit(width.to_uint64())
  c.op(0x7c)
  c.lit(4096UL)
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
/// Translate both streams with a live exclusive mapping lease. On a
/// miss the original instruction handles the next element at the same
/// PC. No helper or external call may intervene before the bulk copy.
fn Code::repeat_move32(
  c : Code,
  step : @ir.Step,
  width : Int32,
  depth : Int32,
) -> Unit {
  let shift = width.ctz()
  let src = c.slot(@ir.SLOTS)
  let dst = c.slot(@ir.SLOTS + 1)
  let backwards = c.slot(@ir.SLOTS + 2)
  let delta = c.slot(@ir.SLOTS + 3)
  c.raw(b"\x02\x40\x02\x40")
  c.indexed_guard()
  // Only the live private arm can drop a prior writer batch. Keep
  // ordinary scalar batching intact when another thread owns the map.
  c.guard_segments((1 << 3) | 1, fallback=true) // DS and ES
  c.publish_word()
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
  c.string_page32(6, src, width, backwards)
  c.string_page32(7, dst, width, backwards)
  // A small positive distance in the direction of travel means a
  // later read needs the *new* bytes. Cap the chunk before the first
  // such read, using physical addresses even for virtual aliases.
  // An overlap inside one element takes the scalar path.
  c.get(dst)
  c.get(src)
  c.op(0x7d)
  c.tee(delta)
  c.raw(b"\x50\x45\x04\x40")
  c.lit(0UL)
  c.get(delta)
  c.op(0x7d)
  c.get(delta)
  c.get(backwards)
  c.raw(b"\xa7\x1b")
  if shift > 0 {
    c.lit(shift.to_uint64())
    c.op(0x88)
  }
  c.bound_count()
  c.op(0x0b)
  c.get(FIRST)
  c.raw(b"\x50\x0d\x00")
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
  for ptr in [src, dst] {
    c.get(ptr)
    c.get(delta)
    c.op(0x7c)
    c.lit(width.to_uint64())
    c.op(0x7c)
    c.set(ptr)
  }
  c.op(0x0b)
  c.get(dst)
  c.get(src)
  c.get(MOVE_ADDRESS)
  c.raw(b"\xfc\x0a\x00\x00")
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
  c.raw(b"\x0b\x0c\x01\x0b")
  c.step(step, depth + 1, 1)
  c.op(0x0b)
}
