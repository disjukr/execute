// SPDX-License-Identifier: MIT

///|
/// The preceding iteration read the left stream. Reuse the cached
/// translation only on a tag hit. A cold entry must not speculatively
/// probe a page it might never need. The sentinel fails the range check.
fn Code::cached_read(c : Code, cursor : Int32) -> Unit {
  let bank = if c.batch || !c.shared { register_bank(cursor) } else { 0 }
  c.value(cursor)
  c.lit(4095UL)
  c.op(0x83)
  c.get(if bank == 0 { DATA } else { bank + 1 })
  c.op(0x7c)
  c.lit(0xffffffffffffffffUL)
  c.value(cursor)
  c.lit(4095UL)
  c.op(0x84)
  c.get(if bank == 0 { BASE } else { bank })
  c.raw(b"\x51\x1b")
  c.set(REMAINDER)
}

///|
/// Reuse the physical addresses after a successful scalar comparison.
/// An indexed loop includes that byte in the vector. A terminated loop
/// compares the next group, so neither stream may contain a zero lane.
fn Code::compare_tail(c : Code, plan : @optimize.CompareLoop) -> Unit {
  let right = c.slot(plan.right)
  c.value(@ir.ZF)
  c.op(0xa7)
  let (offset, skip) = match plan.range {
    Indexed(index, limit, _) => {
      c.value(limit)
      c.value(index)
      c.op(0x7d)
      c.lit(16UL)
      c.raw(b"\x5a\x71")
      (0, 15)
    }
    Terminated(_, _, width) => (width, 16 / width)
  }
  c.get(FUEL)
  c.lit((skip * plan.count).to_uint64())
  c.raw(b"\x5a\x71")
  for address in [REMAINDER, right] {
    c.get(address)
    c.lit(4095UL)
    c.op(0x83)
    c.lit(if address == right { (4080 - offset).to_uint64() } else { 4080UL })
    c.raw(b"\x58\x71")
  }
  c.raw(b"\x04\x40")
  let sample = c.short_access && c.versioned
  if sample {
    c.publish_word()
    c.stripe(FRAME, REMAINDER)
    c.start_generation(LOCK_LOW, STAMP)
    c.stripe(FRAME, right)
    c.start_generation(LOCK_HIGH, CARRY_OUT)
  } else if c.shared {
    c.acquire_pair(REMAINDER, right)
  }
  c.get(REMAINDER)
  c.raw(b"\xfd\x00\x00\x00")
  c.tee(VECTOR)
  c.get(right)
  c.raw(b"\xfd\x00\x00")
  c.uint(offset)
  // xor, any_true, eqz. Both streams must agree in every lane.
  c.raw(b"\xfd\x51\xfd\x53\x45")
  if offset != 0 {
    c.get(VECTOR)
    c.with_index(0xfd, if offset == 1 { 99 } else { 131 })
    c.op(0x71)
  }
  if sample {
    c.end_sample()
    c.op(0x71)
    c.end_sample(word=LOCK_HIGH, generation=CARRY_OUT)
    c.op(0x71)
  }
  c.raw(b"\x04\x40")
  c.get(VECTOR)
  if offset == 2 {
    c.raw(b"\xfd\x19\x07")
  } else {
    c.raw(b"\xfd\x16\x0f")
  }
  c.op(0xad)
  c.set(VALUE + plan.temp)
  fn advance(index : Int32, bytes : UInt64) -> Unit {
    c.value(index)
    c.lit(bytes)
    c.op(0x7c)
    c.set(VALUE + index)
  }
  match plan.range {
    Indexed(index, _, _) => advance(index, 15UL)
    Terminated(a, b, _) => {
      advance(a, 16UL)
      advance(b, 16UL)
    }
  }
  // All CMP flags for equal operands are identical. The PC still
  // names the same fallthrough position after the final comparison.
  c.retire(plan.count * skip)
  c.op(0x0b)
  if c.shared && !sample {
    c.release(pair=true)
  }
  c.op(0x0b)
}
