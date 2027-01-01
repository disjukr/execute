// SPDX-License-Identifier: MIT

///|
const T_X87_ARITH = 21

///|
const T_SHARING = 3

///|
/// Sample m32real only if it fits a resident page. The result may
/// still need the extended handler, so no service or store is allowed.
/// Local 3 holds the complete address including the segment base.
fn Code::t_math_read(c : Code, slow : Int32) -> Unit {
  c.get(3)
  c.lit(0xffffffff00000fffUL)
  c.op(0x83)
  c.lit(4092UL)
  c.op(0x56)
  c.with_index(0x0d, slow)
  c.raw(b"\x02\x7e\x02\x40")
  c.indexed_guard()
  c.low_frame(T_LOW_PAGES, T_CARRY, 0, address=3)
  c.get(3)
  c.lit(4095UL)
  c.raw(b"\x83\x7c")
  c.mem(0x35, 0, 0)
  c.raw(b"\x0c\x01\x0b")
  c.with_index(0x23, T_SHARING)
  c.raw(b"\x41\x02\x47")
  c.with_index(0x0d, slow + 1)
  c.with_index(0x23, T_TRACE)
  c.raw(b"\x41\x01\x71")
  c.with_index(0x0d, slow + 1)
  c.get(FRAME)
  c.get(3)
  c.lit(0xfffff000UL)
  c.raw(b"\x83\x42\x01\x84")
  c.with_index(0x10, T_PROBE)
  c.tee(T_ADDR)
  c.lit(4095UL)
  c.raw(b"\x83\xa7")
  c.with_index(0x0d, slow + 1)
  c.stripe(FRAME, T_ADDR)
  c.start_generation(T_LOCK, T_STAMP, fail=slow + 1)
  c.get(T_ADDR)
  c.get(3)
  c.lit(4095UL)
  c.raw(b"\x83\x7c")
  c.mem(0x35, 0, 0)
  c.end_sample(word=T_LOCK, generation=T_STAMP)
  c.op(0x45)
  c.with_index(0x0d, slow + 1)
  c.op(0x0b)
}

///|
/// A single guarded x87 step. Reuse the JIT emitter's bit-exact
/// conversion, normal-range exclusions and C1 residual calculation.
fn tier0_x87_arithmetic() -> Code {
  let c = Code::new(versioned=true)
  let x = c.slot(FP_VALUE)
  let y = c.slot(FP_VALUE + 1)
  let result = c.slot(FP_VALUE + 2)
  c.op(1)
  c.uint(result + 1 - 4)
  c.op(0x7e)
  c.raw(b"\x02\x40")
  // All exceptions masked, RC=nearest. T_NEXT keeps PC until both
  // sources have passed the checks. No operation here changes FCW.
  c.t_read(@ir.FCW)
  c.tee(T_NEXT)
  c.lit(0xc3fUL)
  c.raw(b"\x83\x42\x3f\x52\x0d\x00")
  c.t_x87_start(false, 0)
  c.get(1)
  c.set(T_PC)
  c.get(2)
  c.set(T_WORD)
  for i in 0..<2 {
    c.t_read(@ir.ST + i)
    c.set(c.slot(@ir.ST + i))
  }
  fn action_bit(flag : Int32) -> Unit {
    c.t_word(8, flag.to_uint64())
    c.op(0xa7)
  }
  action_bit(@tape.FP_MEMORY)
  c.raw(b"\x04\x40")
  c.t_math_read(1)
  c.set(y)
  c.fp_normal(1, None, fail=1)
  c.op(0x05)
  c.t_x87_peer()
  c.t_require_peer(1)
  c.t_x87_peer_read(c.slot(@ir.ST + 2), c.slot(@ir.ST + 3))
  c.op(0x0b)
  fn compute(double : Bool) -> Unit {
    c.fp_extended_source(0, double, 0)
    c.set(x)
    action_bit(@tape.FP_MEMORY)
    c.raw(b"\x04\x40")
    if double {
      c.fp_number(1)
      c.raw(b"\xbb\xbd")
      c.set(y)
    }
    c.op(0x05)
    c.fp_extended_source(1, double, 1)
    c.set(y)
    c.op(0x0b)
    action_bit(@tape.FP_REVERSE)
    c.raw(b"\x04\x40")
    c.get(x)
    c.get(y)
    c.set(x)
    c.set(y)
    c.op(0x0b)
    c.t_word(8, 15UL)
    c.set(T_DATA)
    c.raw(b"\x02\x40")
    for kind in [@fp.MUL, @fp.ADD, @fp.SUB, @fp.DIV, @fp.SQRT] {
      c.get(T_DATA)
      c.lit(kind.to_uint64())
      c.raw(b"\x51\x04\x40")
      if double {
        c.fp_wide_result(2, kind, 0, 1, None)
      } else {
        c.fp_calculation(kind, 0, 1)
        c.raw(b"\xbc\xad")
        c.set(result)
        match kind {
          @fp.MUL => c.fp_normal(2, Some((0, Some(1))))
          @fp.DIV => c.fp_normal(2, Some((0, None)))
          _ => c.fp_normal(2, None)
        }
        c.fp_increment(2, kind, 0, 1, precision=true)
        c.get(T_TEMP)
        c.op(0x84)
        c.set(T_TEMP)
      }
      c.raw(b"\x0c\x01\x0b")
    }
    // A failed result guard exits its if. Only a matching opcode can
    // reach the commit below, so all other paths take the retry.
    c.raw(b"\x0c\x01\x0b")
    // Expand into the two adjacent locals used by the stack helpers.
    c.fp_expand(T_LEFT, result, double)
  }
  // Round to binary32 in PC=24. At 53 or 64 bits, accept only
  // operations proved exact in binary64, including their inverse.
  c.raw(b"\x02\x40")
  c.get(T_NEXT)
  c.lit(0x300UL)
  c.op(0x83)
  c.tee(T_NEXT)
  c.raw(b"\x50\x04\x40")
  compute(false)
  c.raw(b"\x0c\x01\x05")
  c.get(T_NEXT)
  c.lit(0x100UL)
  c.raw(b"\x51\x0d\x00")
  compute(true)
  c.raw(b"\x0c\x01\x0b\x0c\x01\x0b")
  // No further retries. Write the destination before a possible pop.
  action_bit(@tape.FP_PEER)
  c.raw(b"\x04\x40")
  c.t_x87_peer_write(T_LEFT, T_RIGHT)
  // A pop rotates the old ST(0) into ST(7), including its raw payload.
  c.t_read(@ir.ST)
  c.set(T_LEFT)
  c.t_read(@ir.ST + 1)
  c.set(T_RIGHT)
  c.op(0x05)
  c.save(@ir.ST, T_LEFT)
  c.save(@ir.ST + 1, T_RIGHT)
  c.t_update_tag(T_RESULT, T_LEFT, T_RIGHT)
  c.op(0x0b)
  action_bit(@tape.FP_DROP)
  c.raw(b"\x04\x40")
  c.t_x87_rotate(false)
  c.op(0x05)
  c.save(@ir.FTW, T_MASK)
  c.op(0x0b)
  action_bit(@tape.FP_MEMORY)
  c.raw(b"\x04\x40")
  c.save(@ir.FDP, 3)
  c.op(0x0b)
  c.t_x87_commit()
  c.raw(b"\x41\x01\x0f\x0b\x41\x00\x0b")
  c
}
