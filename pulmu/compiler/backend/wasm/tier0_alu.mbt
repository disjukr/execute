// SPDX-License-Identifier: MIT

///|
/// Slots in the interpreter function, private to one instruction.
const T_SIGN = 18

///|
const T_MASK = 19

///|
const T_KIND = 20

///|
const T_CARRY = 21

///|
const T_RESULT = 22

///|
const T_TEMP = 23

///|
/// Private to a single prepared run. A marked ADC/SBB is reachable
/// only after the earlier producer has set this local.
const T_LOCAL_CF = 36

///|
fn Code::t_detail(c : Code, mask : Int32) -> Unit {
  c.t_word(44, mask.to_uint64())
  c.op(0xa7)
}

///|
fn Code::t_width(c : Code, shift : Int32) -> Unit {
  // Shift a byte count directly into its bit-count position.
  c.t_word(shift - 3, 120UL)
  c.raw(b"\x42\x01\x7d")
  c.set(T_SIGN)
  c.raw(b"\x42\x7f\x42\x3f")
  c.get(T_SIGN)
  c.raw(b"\x7d\x88")
  c.set(T_MASK)
}

///|
fn Code::t_reg(c : Code, left : Bool) -> Unit {
  c.t_get(if left { 8 } else { 16 })
  c.t_word(if left { 44 + 11 - 3 } else { 44 + 12 - 3 }, 8UL)
  c.op(0x88)
}

///|
/// T_RESULT is already masked. A 32-bit write clears the high word.
/// Narrow writes affect exactly their byte range, including AH..BH.
fn Code::t_write(c : Code) -> Unit {
  c.get(T_SIGN)
  c.raw(b"\x42\x1f\x5a\x04\x40")
  c.t_slot(8)
  c.get(T_RESULT)
  c.mem(0x37, 3, 0)
  c.op(0x05)
  c.get(T_SIGN)
  c.raw(b"\x42\x0f\x51\x04\x40")
  c.t_slot(8)
  c.get(T_RESULT)
  c.mem(0x3d, 1, 0)
  c.op(0x05)
  c.t_slot(8)
  c.t_word(44 + 11, 1UL)
  c.op(0x7c)
  c.get(T_RESULT)
  c.mem(0x3c, 0, 0)
  c.raw(b"\x0b\x0b")
}

///|
fn Code::t_szp(c : Code) -> Unit {
  c.get(FRAME)
  c.get(T_RESULT)
  c.raw(b"\x50\xad")
  c.mem(0x37, 3, @ir.ZF * 8)
  c.get(FRAME)
  c.get(T_RESULT)
  c.get(T_SIGN)
  c.op(0x88)
  c.mem(0x37, 3, @ir.SF * 8)
  c.get(FRAME)
  c.get(T_RESULT)
  c.lit(255UL)
  c.raw(b"\x83\x7b\x42\x01\x83\x42\x01\x85")
  c.mem(0x37, 3, @ir.PF * 8)
}

///|
fn Code::t_clear(c : Code, slot : Int32) -> Unit {
  c.get(FRAME)
  c.lit(0UL)
  c.mem(0x37, 3, slot * 8)
}

///|
fn Code::t_field(c : Code, slow : Int32) -> Unit {
  c.t_width(44)
  c.t_detail(@tape.IMMEDIATE)
  c.raw(b"\x04\x7e")
  c.t_operand(2)
  c.op(0x05)
  c.t_detail(@tape.MEMORY_RIGHT)
  c.raw(b"\x04\x7e")
  c.t_address()
  c.t_access(false, slow + 2)
  c.get(T_DATA)
  c.op(0x05)
  c.t_reg(false)
  c.t_operand(1)
  c.raw(b"\x83\x0b")
  // Zero-extension uses a zero sign bit.
  c.t_operand(2)
  c.tee(T_TEMP)
  c.op(0x85)
  c.get(T_TEMP)
  c.raw(b"\x7d\x0b")
  c.get(T_MASK)
  c.op(0x83)
  c.set(T_RESULT)
  c.t_write()
}

///|
fn Code::t_rhs(c : Code) -> Unit {
  c.t_detail(@tape.IMMEDIATE)
  c.raw(b"\x04\x7e")
  c.t_operand(2)
  c.op(0x05)
  c.t_reg(false)
  c.op(0x0b)
}

///|
fn Code::t_carry_out(c : Code) -> Unit {
  // Addition compares result and lhs. Subtraction compares lhs and
  // rhs. Equality also carries (borrows) when the old carry was set.
  c.get(T_KIND)
  c.raw(b"\x50\x04\x7f")
  c.get(T_RESULT)
  c.get(T_LEFT)
  c.op(0x54)
  c.get(T_RESULT)
  c.get(T_LEFT)
  c.op(0x51)
  c.get(T_CARRY)
  c.raw(b"\xa7\x71\x72\x05")
  c.get(T_LEFT)
  c.get(T_RIGHT)
  c.op(0x54)
  c.get(T_LEFT)
  c.get(T_RIGHT)
  c.op(0x51)
  c.get(T_CARRY)
  c.raw(b"\xa7\x71\x72\x0b\xad")
}

///|
fn Code::t_arithmetic_flags(c : Code) -> Unit {
  c.t_detail(@tape.KEEP_CF)
  c.raw(b"\x45\x04\x40")
  c.get(FRAME)
  c.t_carry_out()
  c.mem(0x37, 3, @ir.CF * 8)
  c.op(0x0b)
  c.get(FRAME)
  c.get(T_LEFT)
  c.get(T_RIGHT)
  c.op(0x85)
  c.tee(T_TEMP)
  c.get(T_RESULT)
  c.raw(b"\x85\x42\x04\x88\x42\x01\x83")
  c.mem(0x37, 3, @ir.AF * 8)
  c.get(FRAME)
  c.get(T_TEMP)
  c.get(T_KIND)
  c.raw(b"\x42\x01\x7d\x85")
  c.get(T_RESULT)
  c.get(T_LEFT)
  c.raw(b"\x85\x83")
  c.get(T_SIGN)
  c.op(0x88)
  c.mem(0x37, 3, @ir.OF * 8)
}

///|
fn Code::t_alu_result(c : Code) -> Unit {
  c.get(T_KIND)
  c.raw(b"\x42\x02\x54\x04\x7e")
  c.t_detail(@tape.NEGATE)
  c.raw(b"\x04\x40")
  c.get(T_LEFT)
  c.set(T_RIGHT)
  c.lit(0UL)
  c.set(T_LEFT)
  c.op(0x0b)
  c.t_detail(@tape.USE_CF)
  c.raw(b"\x04\x7e")
  c.t_detail(@tape.LOCAL_CF)
  c.raw(b"\x04\x7e")
  c.get(T_LOCAL_CF)
  c.op(0x05)
  c.t_read(@ir.CF)
  c.raw(b"\x0b\x05\x42\x00\x0b")
  c.set(T_CARRY)
  c.get(T_KIND)
  c.raw(b"\x50\x04\x7e")
  c.get(T_LEFT)
  c.get(T_RIGHT)
  c.op(0x7c)
  c.get(T_CARRY)
  c.raw(b"\x7c\x05")
  c.get(T_LEFT)
  c.get(T_RIGHT)
  c.op(0x7d)
  c.get(T_CARRY)
  c.raw(b"\x7d\x0b")
  c.get(T_MASK)
  c.raw(b"\x83\x05")
  for i in 2..<5 {
    if i < 4 {
      c.get(T_KIND)
      c.lit(i.to_uint64())
      c.raw(b"\x51\x04\x7e")
    }
    c.get(T_LEFT)
    c.get(T_RIGHT)
    c.op(0x83 + i - 2)
    if i < 4 {
      c.op(0x05)
    }
  }
  c.raw(b"\x0b\x0b\x0b")
  c.set(T_RESULT)
}

///|
fn Code::t_alu_flags(c : Code) -> Unit {
  c.t_szp()
  c.get(T_KIND)
  c.raw(b"\x42\x02\x54\x04\x40")
  c.t_arithmetic_flags()
  c.op(0x05)
  c.t_clear(@ir.CF)
  c.t_clear(@ir.AF)
  c.t_clear(@ir.OF)
  c.op(0x0b)
}

///|
fn Code::t_alu(c : Code, slow : Int32) -> Unit {
  c.t_width(24)
  c.t_word(44, 7UL)
  c.set(T_KIND)
  c.t_detail(@tape.MEMORY_LEFT | @tape.MEMORY_RIGHT)
  c.raw(b"\x04\x40")
  c.t_address()
  c.t_access(false, slow + 1)
  c.op(0x0b)
  c.t_detail(@tape.MEMORY_LEFT)
  c.raw(b"\x04\x7e")
  c.get(T_DATA)
  c.op(0x05)
  c.t_reg(true)
  c.get(T_MASK)
  c.raw(b"\x83\x0b")
  c.set(T_LEFT)
  c.t_detail(@tape.MEMORY_RIGHT)
  c.raw(b"\x04\x7e")
  c.get(T_DATA)
  c.op(0x05)
  c.t_rhs()
  c.get(T_MASK)
  c.raw(b"\x83\x0b")
  c.set(T_RIGHT)
  c.t_alu_result()
  c.t_detail(@tape.FLAGS_ONLY)
  c.raw(b"\x45\x04\x40")
  c.t_write()
  c.op(0x0b)
  // KEEP_FLAGS is unconditional for NOT (distance zero). An elided
  // producer must publish its real flags if this slice can finish
  // before the overwrites. Neither case can feed a fused branch.
  c.t_detail(@tape.KEEP_FLAGS)
  c.raw(b"\x04\x40")
  c.get(FUEL)
  c.t_word(32, 4095UL)
  c.raw(b"\x56\x04\x40")
  c.t_operand(1)
  c.tee(T_TEMP)
  c.op(0x50)
  c.with_index(0x0d, slow + 3)
  c.get(T_TEMP)
  c.raw(b"\xa7\x41\xc0\x00\x71\x04\x40")
  c.get(FRAME)
  c.get(T_RESULT)
  c.raw(b"\x50\xad")
  c.mem(0x37, 3, @ir.ZF * 8)
  c.op(0x0b)
  c.get(T_TEMP)
  c.raw(b"\xa7\x41\x03\x71\x04\x40")
  // Logical operations clear CF. Arithmetic produces a normalized bit.
  c.get(T_KIND)
  c.raw(b"\x42\x02\x54\x04\x7e")
  c.t_carry_out()
  c.raw(b"\x05\x42\x00\x0b")
  c.set(T_LOCAL_CF)
  c.get(T_TEMP)
  c.lit(@tape.FORWARD_CF)
  c.raw(b"\x52\x04\x40")
  c.get(FRAME)
  c.get(T_LOCAL_CF)
  c.mem(0x37, 3, @ir.CF * 8)
  c.raw(b"\x0b\x0b")
  c.with_index(0x0c, slow + 3)
  c.raw(b"\x0b\x0b")
  c.t_alu_flags()
  c.t_follow_zero()
}

///|
/// Reserve one ordinary, non-executable dword. No guest memory
/// service or failure edge is allowed after acquiring the stripe.
/// An odd local denotes a private page, even when a valid lock can
/// be at address zero. UPDATE32 cannot be part of a leased batch.
fn Code::t_update_pointer(c : Code, slow : Int32) -> Unit {
  c.t_address()
  c.get(T_ADDR)
  c.lit(0xffffffff00000fffUL)
  c.op(0x83)
  c.lit(4092UL)
  c.op(0x56)
  c.with_index(0x0d, slow)
  c.raw(b"\x02\x40\x02\x40")
  c.indexed_guard()
  c.low_frame(T_LOW_PAGES, T_DATA, 0, address=T_ADDR)
  c.set(T_DATA)
  c.lit(1UL)
  c.set(T_LOCK)
  c.raw(b"\x0c\x01\x0b")
  c.t_resident_stripe(T_ADDR, T_DATA, true, slow + 1)
  c.set(T_LOCK)
  c.spin(T_LOCK, stamp=T_STAMP)
  c.op(0x0b)
  c.get(T_DATA)
  c.get(T_ADDR)
  c.lit(4095UL)
  c.raw(b"\x83\x7c")
  c.set(T_DATA)
}

///|
fn Code::t_update32(c : Code, slow : Int32) -> Unit {
  c.t_update_pointer(slow)
  c.get(T_DATA)
  c.mem(0x35, 0, 0)
  c.set(T_LEFT)
  c.t_rhs()
  c.raw(b"\xa7\xad")
  c.set(T_RIGHT)
  c.lit(31UL)
  c.set(T_SIGN)
  c.lit(0xffffffffUL)
  c.set(T_MASK)
  c.t_word(44, 7UL)
  c.set(T_KIND)
  c.t_alu_result()
  c.get(T_DATA)
  c.get(T_RESULT)
  c.mem(0x3e, 0, 0)
  c.get(T_LOCK)
  c.raw(b"\xa7\x41\x01\x71\x45\x04\x40")
  c.unlock(T_LOCK, scratch=T_STAMP, stamp=T_STAMP)
  c.op(0x0b)
  // NOT preserves every flag. Other forms use the same inputs,
  // masked result and carry bit as the register path.
  c.t_detail(@tape.KEEP_FLAGS)
  c.raw(b"\x45\x04\x40")
  c.t_alu_flags()
  c.op(0x0b)
}

///|
fn Code::t_test_reg(c : Code) -> Unit {
  c.t_width(24)
  c.t_get(8)
  c.get(T_MASK)
  c.op(0x83)
  c.set(T_RESULT)
  c.t_szp()
  c.t_clear(@ir.CF)
  c.t_clear(@ir.AF)
  c.t_clear(@ir.OF)
  c.t_follow_zero()
}

///|
/// Reuse the masked result after publishing every flag. The common
/// commit will charge one more instruction for the arithmetic itself.
fn Code::t_follow_zero(c : Code) -> Unit {
  c.t_detail(@tape.FOLLOW_ZERO)
  c.raw(b"\x04\x40")
  c.get(FUEL)
  c.raw(b"\x42\x01\x56\x04\x40")
  c.get(FUEL)
  c.raw(b"\x42\x01\x7d")
  c.set(FUEL)
  c.get(T_CURSOR)
  c.raw(b"\x41\x18\x6a")
  c.set(T_CURSOR)
  c.t_operand(1)
  c.t_operand(0)
  c.raw(b"\x42\x3c\x88")
  c.get(T_NEXT)
  c.op(0x7c)
  c.get(T_RESULT)
  c.op(0x50)
  c.t_detail(@tape.INVERT_ZERO)
  c.raw(b"\x45\x45\x73\x1b")
  c.set(T_NEXT)
  c.raw(b"\x0b\x0b")
}

///|
/// IMUL writes the truncated product and the two overflow flags.
/// Magnitudes avoid a trapping signed division for INT64_MIN / -1.
fn Code::t_product(c : Code, slow : Int32) -> Unit {
  c.t_width(24)
  c.lit(1UL)
  c.get(T_SIGN)
  c.op(0x86)
  c.set(T_TEMP)
  c.t_detail(@tape.MEMORY_LEFT | @tape.MEMORY_RIGHT)
  c.raw(b"\x04\x40")
  c.t_address()
  c.t_access(false, slow + 1)
  c.op(0x0b)
  for
    (slot, location) in [
      (T_LEFT, @tape.MEMORY_LEFT),
      (T_RIGHT, @tape.MEMORY_RIGHT),
    ] {
    c.t_detail(location)
    c.raw(b"\x04\x7e")
    c.get(T_DATA)
    c.op(0x05)
    if slot == T_RIGHT {
      c.t_detail(@tape.IMMEDIATE)
      c.raw(b"\x04\x7e")
      c.t_operand(2)
      c.op(0x05)
      c.t_get(44)
      c.op(0x0b)
    } else {
      c.t_get(16)
    }
    c.op(0x0b)
    c.get(T_MASK)
    c.op(0x83)
    c.get(T_TEMP)
    c.op(0x85)
    c.get(T_TEMP)
    c.op(0x7d)
    c.set(slot)
  }
  c.get(T_LEFT)
  c.get(T_RIGHT)
  c.op(0x7e)
  c.tee(T_DATA)
  c.get(T_MASK)
  c.op(0x83)
  c.set(T_RESULT)
  c.get(T_SIGN)
  c.raw(b"\x42\x3f\x51\x04\x7f")
  c.get(T_RIGHT)
  c.raw(b"\x50\x04\x7f\x41\x00\x05")
  fn magnitude(i : Int32) -> Unit {
    c.lit(0UL)
    c.get(i)
    c.op(0x7d)
    c.get(i)
    c.get(i)
    c.raw(b"\x42\x00\x53\x1b")
  }
  magnitude(T_LEFT)
  c.lit(0x7fffffffffffffffUL)
  c.get(T_LEFT)
  c.get(T_RIGHT)
  c.raw(b"\x85\x42\x3f\x88\x7c")
  magnitude(T_RIGHT)
  c.raw(b"\x80\x56\x0b\x05")
  c.get(T_RESULT)
  c.get(T_TEMP)
  c.op(0x85)
  c.get(T_TEMP)
  c.op(0x7d)
  c.get(T_DATA)
  c.raw(b"\x52\x0b\xad")
  c.set(T_CARRY)
  c.save(@ir.CF, T_CARRY)
  c.save(@ir.OF, T_CARRY)
  c.t_write()
}

///|
fn Code::t_shift(c : Code) -> Unit {
  c.t_width(24)
  c.t_word(44, 7UL)
  c.set(T_KIND)
  c.t_reg(true)
  c.get(T_MASK)
  c.op(0x83)
  c.set(T_LEFT)
  c.t_rhs()
  c.get(T_SIGN)
  c.raw(b"\x42\x1f\x84\x83")
  c.tee(T_RIGHT)
  c.raw(b"\x50\x04\x40")
  // A zero count still zero-extends a 32-bit destination.
  c.get(T_LEFT)
  c.set(T_RESULT)
  c.op(0x05)
  c.get(T_KIND)
  c.raw(b"\x50\x04\x40")
  c.get(T_LEFT)
  c.get(T_RIGHT)
  c.op(0x86)
  c.get(T_MASK)
  c.op(0x83)
  c.set(T_RESULT)
  // Including shifts by the full operand width, avoiding Wasm's
  // implicit modulo on the negative shift when count > width.
  c.get(T_SIGN)
  c.raw(b"\x42\x01\x7c")
  c.get(T_RIGHT)
  c.op(0x7d)
  c.tee(T_TEMP)
  c.raw(b"\x42\x00\x53\x04\x7e\x42\x00\x05")
  c.get(T_LEFT)
  c.get(T_TEMP)
  c.raw(b"\x88\x42\x01\x83\x0b")
  c.set(T_CARRY)
  c.op(0x05)
  c.get(T_KIND)
  c.raw(b"\x42\x02\x51\x04\x7e")
  c.get(T_LEFT)
  c.lit(1UL)
  c.get(T_SIGN)
  c.op(0x86)
  c.tee(T_TEMP)
  c.op(0x85)
  c.get(T_TEMP)
  c.op(0x7d)
  c.tee(T_TEMP)
  c.get(T_RIGHT)
  c.raw(b"\x87\x05")
  c.get(T_LEFT)
  c.tee(T_TEMP)
  c.get(T_RIGHT)
  c.raw(b"\x88\x0b")
  c.get(T_MASK)
  c.op(0x83)
  c.set(T_RESULT)
  c.get(T_TEMP)
  c.get(T_RIGHT)
  c.raw(b"\x42\x01\x7d\x88\x42\x01\x83")
  c.set(T_CARRY)
  c.op(0x0b)
  c.t_szp()
  c.save(@ir.CF, T_CARRY)
  c.t_clear(@ir.AF)
  c.get(FRAME)
  c.get(T_RIGHT)
  c.raw(b"\x42\x01\x51\x04\x7e")
  c.t_read(@ir.SF)
  c.get(T_CARRY)
  c.get(T_LEFT)
  c.get(T_SIGN)
  c.op(0x88)
  c.get(T_KIND)
  c.raw(b"\x50\x1b\x85\x05\x42\x00\x0b")
  c.mem(0x37, 3, @ir.OF * 8)
  c.op(0x0b)
  c.t_write()
}
