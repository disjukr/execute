// SPDX-License-Identifier: MIT

///|
/// Recompute tags from both raw halves. A nonempty tag supplied by
/// FRSTOR need not already describe the value in the cell.
fn Code::t_classify(c : Code, lo : Int32, hi : Int32) -> Unit {
  c.lit(1UL)
  c.lit(2UL)
  c.lit(0UL)
  c.get(hi)
  c.lit(32767UL)
  c.op(0x83)
  c.tee(T_KIND)
  c.raw(b"\x42\x01\x7d")
  c.lit(32765UL)
  c.op(0x56)
  c.get(lo)
  c.raw(b"\x42\x00\x59\x72\x1b")
  c.get(T_KIND)
  c.get(lo)
  c.raw(b"\x84\x50\x1b")
}

///|
fn Code::t_update_tag(c : Code, shift : Int32, lo : Int32, hi : Int32) -> Unit {
  c.get(T_MASK)
  c.lit(65535UL)
  c.lit(3UL)
  c.get(shift)
  c.raw(b"\x86\x85\x83")
  c.t_classify(lo, hi)
  c.get(shift)
  c.raw(b"\x86\x84")
  c.set(T_MASK)
}

///|
/// The peer pointer follows the logical ST(i) slots. T_SIGN holds the
/// physical tag shift before any change to TOP.
fn Code::t_x87_peer(c : Code) -> Unit {
  c.get(FRAME)
  c.t_word(16, 14UL)
  c.tee(T_SIGN)
  c.raw(b"\x42\x03\x86\x7c")
  c.set(T_ADDR)
  c.get(T_TEMP)
  c.raw(b"\x42\x0a\x88")
  c.get(T_SIGN)
  c.raw(b"\x7c\x42\x0e\x83")
  c.set(T_SIGN)
}

///|
fn Code::t_require_peer(c : Code, slow : Int32) -> Unit {
  c.get(T_MASK)
  c.get(T_SIGN)
  c.raw(b"\x88\x42\x03\x83\x42\x03\x51")
  c.with_index(0x0d, slow)
}

///|
fn Code::t_x87_peer_read(c : Code, lo : Int32, hi : Int32) -> Unit {
  c.get(T_ADDR)
  c.mem(0x29, 3, @ir.ST * 8)
  c.set(lo)
  c.get(T_ADDR)
  c.mem(0x29, 3, (@ir.ST + 1) * 8)
  c.set(hi)
}

///|
fn Code::t_x87_peer_write(c : Code, lo : Int32, hi : Int32) -> Unit {
  c.get(T_ADDR)
  c.get(lo)
  c.mem(0x37, 3, @ir.ST * 8)
  c.get(T_ADDR)
  c.get(hi)
  c.mem(0x37, 3, (@ir.ST + 1) * 8)
  c.t_update_tag(T_SIGN, lo, hi)
}

///|
/// No arithmetic, narrowing or re-encoding. Keep every unsupported
/// 80-bit image intact, including the sign and payload of a NaN.
/// Branch to the bound handler before any write on a fault.
fn Code::t_x87_register(c : Code, slow : Int32) -> Unit {
  c.raw(b"\x02\x40")
  c.t_word(8, 255UL)
  c.tee(T_DATA)
  c.raw(b"\x50\x04\x40")
  // FNSTSW AX does not wait for exceptions or update FIP and FOP.
  c.get(FRAME)
  c.t_read(@ir.FSW)
  c.mem(0x3d, 1, 0)
  c.raw(b"\x0c\x01\x0b")
  fn is_action(op : Int32) -> Unit {
    c.get(T_DATA)
    c.lit(op.to_uint64())
    c.op(0x51)
  }
  // The push group checks the destination below TOP before reading a peer.
  c.get(T_DATA)
  c.lit(@tape.FP_ZERO.to_uint64())
  c.raw(b"\x58\x04\x40")
  c.t_x87_start(true, slow + 2)
  is_action(@tape.FP_DUP)
  c.raw(b"\x04\x40")
  c.t_x87_peer()
  c.t_require_peer(slow + 3)
  c.t_x87_peer_read(T_LEFT, T_RIGHT)
  c.op(0x05)
  is_action(@tape.FP_ONE)
  c.raw(b"\x04\x40")
  let (sig, exp) = @ir.x87_constant(0)
  c.lit(sig)
  c.set(T_LEFT)
  c.lit(exp)
  c.set(T_RIGHT)
  c.op(0x05)
  c.lit(0UL)
  c.set(T_LEFT)
  c.lit(0UL)
  c.set(T_RIGHT)
  c.op(0x0b)
  c.op(0x0b)
  c.t_x87_rotate(true, classify=true)
  c.op(0x05)
  c.t_x87_start(false, slow + 2)
  c.t_read(@ir.ST)
  c.set(T_LEFT)
  c.t_read(@ir.ST + 1)
  c.set(T_RIGHT)
  c.get(T_DATA)
  c.lit(@tape.FP_SIGN.to_uint64())
  c.raw(b"\x5a\x04\x40")
  c.get(T_RIGHT)
  c.lit(0x7fffUL)
  c.op(0x83)
  c.get(T_RIGHT)
  c.lit(0x8000UL)
  c.op(0x85)
  is_action(@tape.FP_ABS)
  c.op(0x1b)
  c.set(T_RIGHT)
  c.save(@ir.ST + 1, T_RIGHT)
  c.t_update_tag(T_RESULT, T_LEFT, T_RIGHT)
  c.save(@ir.FTW, T_MASK)
  c.op(0x05)
  c.t_x87_peer()
  is_action(@tape.FP_SWAP)
  c.raw(b"\x04\x40")
  c.t_require_peer(slow + 4)
  c.t_x87_peer_read(T_CARRY, T_TARGET)
  c.t_update_tag(T_RESULT, T_CARRY, T_TARGET)
  c.save(@ir.ST, T_CARRY)
  c.save(@ir.ST + 1, T_TARGET)
  c.op(0x0b)
  c.t_x87_peer_write(T_LEFT, T_RIGHT)
  is_action(@tape.FP_POP)
  c.raw(b"\x04\x40")
  c.t_x87_rotate(false)
  c.op(0x05)
  c.save(@ir.FTW, T_MASK)
  c.raw(b"\x0b\x0b\x0b")
  c.t_x87_commit()
  c.op(0x0b)
}
