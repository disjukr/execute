// SPDX-License-Identifier: MIT

///|
/// FSW and FTW refer to physical cells, but the frame keeps ST(i)
/// in logical order. Move both halves of every slot, including the
/// unused cells exposed by FXSAVE. The popped image remains in ST(7).
fn Code::t_x87_rotate(c : Code, push : Bool, classify~ : Bool = false) -> Unit {
  for i in 0..<7 {
    let src = @ir.ST + 2 * (if push { 6 - i } else { i + 1 })
    let dst = src + (if push { 2 } else { -2 })
    c.get(FRAME)
    c.get(FRAME)
    c.op(0xfd)
    c.mem(0x00, 3, src * 8)
    c.op(0xfd)
    c.mem(0x0b, 3, dst * 8)
  }
  let slot = @ir.ST + (if push { 0 } else { 14 })
  c.save(slot, T_LEFT)
  c.save(slot + 1, T_RIGHT)
  c.get(FRAME)
  c.get(T_MASK)
  c.lit(65535UL)
  c.lit(3UL)
  c.get(T_RESULT)
  c.raw(b"\x86\x85\x83")
  if push && classify {
    c.t_classify(T_LEFT, T_RIGHT)
  } else if push {
    // Only signed zero has a zero magnitude after validation.
    c.get(T_KIND)
    c.raw(b"\x50\xad")
  } else {
    c.lit(3UL)
  }
  c.get(T_RESULT)
  c.raw(b"\x86\x84")
  c.mem(0x37, 3, @ir.FTW * 8)
  // Replace TOP separately from the other status bits.
  c.get(T_TEMP)
  c.lit(0xc7ffUL)
  c.op(0x83)
  c.get(T_TEMP)
  c.lit(0x800UL)
  c.op(if push { 0x7d } else { 0x7c })
  c.lit(0x3800UL)
  c.raw(b"\x83\x84")
  c.set(T_TEMP)
}

///|
/// All signed dwords are exactly representable in binary64. A
/// floating load can only bypass the handler for a normal value
/// or signed zero, independently of precision and rounding modes.
fn Code::t_fld(c : Code, op : Int32, slow : Int32) -> Unit {
  let wide = op == @tape.FLD64
  c.t_access(false, slow, fixed=if wide { 8 } else { 4 }, direct64=wide)
  if op == @tape.FILD32 {
    c.get(T_DATA)
    c.raw(b"\xa7\xb7\xbd")
    c.set(T_DATA)
  } else {
    c.get(T_DATA)
    c.lit(if wide { 0x7fffffffffffffffUL } else { 0x7fffffffUL })
    c.op(0x83)
    c.tee(T_KIND)
    c.lit(if wide { 0x0010000000000000UL } else { 0x00800000UL })
    c.op(0x7d)
    c.lit(if wide { 0x7fe0000000000000UL } else { 0x7f000000UL })
    c.op(0x5a)
    c.get(T_KIND)
    c.raw(b"\x50\x45\x71")
    c.with_index(0x0d, slow)
  }
  c.fp_expand_bits(T_LEFT, T_DATA, T_KIND, op != @tape.FLD32)
  c.t_x87_rotate(true)
}

///|
/// T_DATA holds the truncated magnitude or real encoding, T_RIGHT
/// the sign and exponent. The aligned discarded bits are on the
/// stack. Keep PE and C1 private until the memory access succeeds.
fn Code::t_round_store(c : Code, slow : Int32, real : Bool?) -> Unit {
  c.tee(T_CARRY)
  c.raw(b"\x50\x45\x04\x40")
  c.t_read(@ir.FCW)
  c.tee(T_SIGN)
  c.raw(b"\x42\x20\x83\x50")
  if real is Some(wide) {
    // A carry out of the largest normal exponent can overflow.
    c.get(T_KIND)
    c.lit(if wide { 17406UL } else { 16510UL })
    c.raw(b"\x51\x72")
  }
  c.with_index(0x0d, slow + 1)
  c.get(T_TEMP)
  c.raw(b"\x42\x20\x84")
  c.set(T_TEMP)
  c.get(T_SIGN)
  if real is None {
    // FISTTP sets both RC bits locally and still reports precision.
    c.t_word(8, 2UL)
    c.lit(0x600UL)
    c.raw(b"\x7e\x84")
  }
  c.lit(0xc00UL)
  c.op(0x83)
  c.tee(T_SIGN)
  c.raw(b"\x50\x04\x7f")
  // The threshold is half minus one for an odd retained bit.
  // An integer conversion can discard all 64 bits.
  c.get(T_CARRY)
  c.lit(0x8000000000000000UL)
  c.get(T_DATA)
  c.raw(b"\x42\x01\x83\x7d\x56\x05")
  // Toward -infinity for negatives, +infinity for positives.
  c.get(T_SIGN)
  c.lit(0x800UL)
  c.get(T_RIGHT)
  c.raw(b"\x42\x05\x88")
  c.lit(0x400UL)
  c.raw(b"\x83\x7d\x51\x0b\x04\x40")
  c.get(T_DATA)
  c.raw(b"\x42\x01\x7c")
  c.set(T_DATA)
  c.get(T_TEMP)
  c.lit(0x200UL)
  c.op(0x84)
  c.set(T_TEMP)
  c.raw(b"\x0b\x0b")
}

///|
/// Convert a signed zero or normalized extended number directly to
/// an integer. Keep the 64-bit magnitude until the final width check.
fn Code::t_fist(c : Code, slow : Int32) -> Unit {
  c.get(T_RIGHT)
  c.lit(32767UL)
  c.op(0x83)
  c.tee(T_KIND)
  c.get(T_LEFT)
  c.raw(b"\x84\x50\x04\x40\x42\x00")
  c.set(T_DATA)
  c.op(0x05)
  // Require the explicit integer bit and an exponent in 1..16446.
  c.get(T_KIND)
  c.raw(b"\x42\x01\x7d")
  c.lit(16446UL)
  c.op(0x5a)
  c.get(T_LEFT)
  c.raw(b"\x42\x00\x59\x72")
  c.with_index(0x0d, slow + 1)
  c.get(T_KIND)
  c.lit(16383UL)
  c.raw(b"\x54\x04\x7e")
  // Below one, only the binade starting at 0.5 can reach a tie.
  c.lit(0UL)
  c.set(T_DATA)
  c.get(T_LEFT)
  c.lit(1UL)
  c.get(T_KIND)
  c.lit(16382UL)
  c.raw(b"\x51\x1b\x05")
  c.get(T_LEFT)
  c.lit(16446UL)
  c.get(T_KIND)
  c.op(0x7d)
  c.tee(T_KIND)
  c.op(0x88)
  c.set(T_DATA)
  // When the shift is zero all 64 bits are already integral.
  c.lit(0UL)
  c.get(T_LEFT)
  c.lit(0UL)
  c.get(T_KIND)
  c.raw(b"\x7d\x86")
  c.get(T_KIND)
  c.raw(b"\x50\x1b\x0b")
  c.t_round_store(slow + 1, None)
  // The negative limit has one additional unit of magnitude.
  c.get(T_DATA)
  c.t_operand(2)
  c.get(T_RIGHT)
  c.raw(b"\x42\x30\x86\x42\x3f\x87")
  c.tee(T_SIGN)
  c.raw(b"\x7d\x56")
  c.with_index(0x0d, slow + 1)
  c.get(T_DATA)
  c.get(T_SIGN)
  c.op(0x85)
  c.get(T_SIGN)
  c.op(0x7d)
  c.set(T_DATA)
  c.op(0x0b)
}

///|
/// Check the entire significand and exponent before committing.
/// No decision to retry is allowed after the memory store.
fn Code::t_fst(c : Code, op : Int32, slow : Int32) -> Unit {
  c.t_read(@ir.ST)
  c.set(T_LEFT)
  c.t_read(@ir.ST + 1)
  c.set(T_RIGHT)
  if op == @tape.FIST {
    c.t_fist(slow)
    c.t_access(true, slow)
  } else {
    let wide = op == @tape.FST64
    c.fp_pack(T_LEFT, T_KIND, wide, slow, exact=false)
    c.set(T_DATA)
    c.get(T_LEFT)
    c.lit(if wide { 53UL } else { 24UL })
    c.op(0x86)
    c.t_round_store(slow, Some(wide))
    c.t_access(true, slow, fixed=if wide { 8 } else { 4 }, direct64=wide)
  }
  c.t_word(8, 1UL)
  c.raw(b"\xa7\x04\x40")
  c.t_x87_rotate(false)
  c.op(0x0b)
}

///|
/// Test the current masks before an x87 operation waits. The
/// caller may need the old status after a successful check.
fn Code::t_fp_wait(c : Code, slow : Int32, keep~ : Bool = false) -> Unit {
  c.t_read(@ir.FSW)
  if keep {
    c.tee(T_TEMP)
  }
  c.t_read(@ir.FCW)
  c.raw(b"\x42\x7f\x85\x83\x42\x3f\x83\x50\x45")
  c.with_index(0x0d, slow)
}

///|
/// Control and status transfers leave FIP, FOP, FDP and C1 intact.
/// FWAIT and FLDCW check pending exceptions before any address
/// translation. The nonwaiting stores also work with a pending #MF.
fn Code::t_control(c : Code, op : Int32, slow : Int32) -> Unit {
  if op == @tape.FWAIT {
    return c.t_fp_wait(slow)
  }
  if op == @tape.CONTROL_STORE {
    c.t_address()
    c.t_get(8)
    c.set(T_DATA)
    return c.t_access(true, slow, control=true)
  }
  c.t_word(24, 2UL)
  c.raw(b"\xa7\x04\x40")
  c.t_fp_wait(slow + 1)
  c.op(0x0b)
  c.t_address()
  c.t_access(false, slow, control=true)
  // LDMXCSR rejects reserved high bits after the read. Report
  // the original PC without touching the register or rereading
  // memory. A zero-extended FLDCW operand always passes.
  c.get(T_DATA)
  c.raw(b"\x42\x10\x88\x50\x45\x04\x40")
  c.lit(18UL)
  c.set(STOP)
  c.get(T_PC)
  c.set(FAULT)
  c.with_index(0x0c, slow + 5)
  c.op(0x0b)
  c.t_slot(8)
  c.get(T_DATA)
  c.mem(0x37, 3, 0)
}

///|
/// Both forms wait for pending exceptions. Check the physical tag
/// before any translation and defer all stack writes until success.
/// T_TEMP holds the new status with C1 cleared, T_RESULT the tag
/// offset and T_MASK the old physical tag word.
fn Code::t_x87_start(c : Code, load : Bool, slow : Int32) -> Unit {
  c.t_fp_wait(slow, keep=true)
  c.get(T_TEMP)
  c.lit(0xfdffUL)
  c.op(0x83)
  c.set(T_TEMP)
  c.t_read(@ir.FTW)
  c.tee(T_MASK)
  c.get(T_TEMP)
  if load {
    c.lit(2048UL)
    c.op(0x7d)
  }
  c.raw(b"\x42\x0a\x88\x42\x0e\x83")
  c.tee(T_RESULT)
  c.raw(b"\x88\x42\x03\x83\x42\x03")
  c.op(if load { 0x52 } else { 0x51 })
  c.with_index(0x0d, slow)
}

///|
fn Code::t_x87_memory(c : Code, op : Int32, slow : Int32) -> Unit {
  let load = op is (@tape.FLD32 | @tape.FLD64 | @tape.FILD32)
  c.t_x87_start(load, slow)
  c.t_address()
  if load {
    c.t_fld(op, slow)
  } else {
    c.t_fst(op, slow)
  }
  c.save(@ir.FDP, T_ADDR)
  c.t_x87_commit()
}

///|
fn Code::t_x87_commit(c : Code) -> Unit {
  c.save(@ir.FIP, T_PC)
  c.save(@ir.FSW, T_TEMP)
  c.get(FRAME)
  c.t_word(44, 2047UL)
  c.mem(0x37, 3, @ir.FOP * 8)
}
