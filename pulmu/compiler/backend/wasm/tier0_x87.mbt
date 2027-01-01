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
    // A zero exponent denotes either sign of zero after validation.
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
/// Load a normal binary32 number or signed zero exactly. Keep the
/// raw sign in the exponent word and make the integer bit explicit.
fn Code::t_fld32(c : Code, slow : Int32) -> Unit {
  c.t_access(false, slow, fixed=4)
  c.get(T_DATA)
  c.raw(b"\x42\x17\x88")
  c.lit(255UL)
  c.raw(b"\x83")
  c.tee(T_KIND)
  c.raw(b"\x42\x01\x7d")
  c.lit(253UL)
  c.raw(b"\x56\x04\x40")
  c.get(T_DATA)
  c.lit(0x7fffffffUL)
  c.raw(b"\x83\x50\x45")
  c.with_index(0x0d, slow + 1)
  c.op(0x0b)
  c.get(T_DATA)
  c.raw(b"\x42\x28\x86")
  c.lit(0x8000000000000000UL)
  c.raw(b"\x84\x42\x00")
  c.get(T_KIND)
  c.raw(b"\xa7\x1b")
  c.set(T_LEFT)
  c.get(T_DATA)
  c.raw(b"\x42\x10\x88")
  c.lit(32768UL)
  c.op(0x83)
  c.get(T_KIND)
  c.lit(16256UL)
  c.raw(b"\x7c\x42\x00")
  c.get(T_KIND)
  c.raw(b"\xa7\x1b\x84")
  c.set(T_RIGHT)
  c.t_x87_rotate(true)
}

///|
/// Store only an exact normal binary32 number or signed zero. Leave
/// rounding, range exceptions and unsupported encodings to the handler.
/// No decision to retry is allowed after the memory store commits.
fn Code::t_fst32(c : Code, slow : Int32) -> Unit {
  c.t_read(@ir.ST)
  c.set(T_LEFT)
  c.t_read(@ir.ST + 1)
  c.tee(T_RIGHT)
  c.lit(32767UL)
  c.op(0x83)
  c.tee(T_KIND)
  c.raw(b"\x50\x04\x7e")
  c.get(T_LEFT)
  c.raw(b"\x50\x45")
  c.with_index(0x0d, slow + 1)
  c.lit(0UL)
  c.op(0x05)
  c.get(T_KIND)
  c.lit(16257UL)
  c.op(0x7d)
  c.lit(253UL)
  c.op(0x56)
  c.with_index(0x0d, slow + 1)
  c.get(T_LEFT)
  c.lit(0x800000ffffffffffUL)
  c.op(0x83)
  c.lit(0x8000000000000000UL)
  c.op(0x52)
  c.with_index(0x0d, slow + 1)
  c.get(T_LEFT)
  c.raw(b"\x42\x01\x86\x42\x29\x88")
  c.get(T_KIND)
  c.lit(16256UL)
  c.raw(b"\x7d\x42\x17\x86\x84\x0b")
  c.get(T_RIGHT)
  c.lit(32768UL)
  c.raw(b"\x83\x42\x10\x86\x84")
  c.set(T_DATA)
  c.t_access(true, slow, fixed=4)
  c.t_word(8, 1UL)
  c.raw(b"\xa7\x04\x40")
  c.t_x87_rotate(false)
  c.op(0x0b)
}

///|
/// Both forms wait for pending exceptions. Check the physical tag
/// before any translation and defer all stack writes until success.
/// T_TEMP holds the new status with C1 cleared, T_RESULT the tag
/// offset and T_MASK the old physical tag word.
fn Code::t_x87_start(c : Code, load : Bool, slow : Int32) -> Unit {
  c.t_read(@ir.FSW)
  c.tee(T_TEMP)
  c.t_read(@ir.FCW)
  c.raw(b"\x42\x7f\x85\x83\x42\x3f\x83\x50\x45")
  c.with_index(0x0d, slow)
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
fn Code::t_x87_memory(c : Code, load : Bool, slow : Int32) -> Unit {
  c.t_x87_start(load, slow)
  c.t_address()
  if load {
    c.t_fld32(slow)
  } else {
    c.t_fst32(slow)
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
