// SPDX-License-Identifier: MIT

///|
const T_DIRECTED = 18

///|
const T_X87_ARITH = 22

///|
/// Sample m32real or m64real only if it fits a resident page. The result may
/// still need the extended handler, so no service or store is allowed.
/// Local 3 holds the complete address including the segment base.
fn Code::t_math_read(c : Code, wide : Bool, slow : Int32) -> Unit {
  c.get(3)
  c.lit(0xffffffff00000fffUL)
  c.op(0x83)
  c.lit(if wide { 4088UL } else { 4092UL })
  c.op(0x56)
  c.with_index(0x0d, slow)
  c.raw(b"\x02\x7e\x02\x40")
  c.indexed_guard()
  c.low_frame(T_LOW_PAGES, T_CARRY, 0, address=3)
  c.get(3)
  c.lit(4095UL)
  c.raw(b"\x83\x7c")
  c.mem(if wide { 0x29 } else { 0x35 }, 0, 0)
  c.raw(b"\x0c\x01\x0b")
  c.t_resident_stripe(3, T_ADDR, false, slow + 1)
  c.start_generation(T_LOCK, T_STAMP, fail=slow + 1)
  c.get(T_ADDR)
  c.get(3)
  c.lit(4095UL)
  c.raw(b"\x83\x7c")
  c.mem(if wide { 0x29 } else { 0x35 }, 0, 0)
  c.end_sample(word=T_LOCK, generation=T_STAMP)
  c.op(0x45)
  c.with_index(0x0d, slow + 1)
  c.op(0x0b)
}

///|
fn Code::t_math_bit(c : Code, flag : Int32, shift~ : Int32 = 8) -> Unit {
  c.t_word(shift, flag.to_uint64())
  c.op(0xa7)
}

///|
/// Read both operands exactly. The memory arm already holds a
/// validated binary32 or binary64. Register operands still need
/// conversion from their raw 80-bit cells.
fn Code::t_math_operands(c : Code, double : Bool) -> Unit {
  let x = c.slot(FP_VALUE)
  let y = c.slot(FP_VALUE + 1)
  c.fp_extended_source(0, double, 0)
  c.set(x)
  c.t_math_bit(@tape.FP_MEMORY)
  c.raw(b"\x04\x40")
  // The direct binary32 calculation needs an exact, normal input
  // or signed zero. The nested checks exit the entire operation.
  c.t_math_bit(8, shift=24)
  if double {
    c.raw(b"\x45\x04\x40")
    c.fp_number(1)
    c.raw(b"\xbb\xbd")
    c.set(y)
  } else {
    c.raw(b"\x04\x40")
    c.fp_convert(@fp.F64, FP_VALUE + 1, false, fail=2)
    c.set(y)
    c.fp_normal(1, None, fail=2)
  }
  c.op(0x0b)
  c.op(0x05)
  c.fp_extended_source(1, double, 1)
  c.set(y)
  c.op(0x0b)
}

///|
/// A normal binary32 number and a midpoint between neighbouring
/// binary32 values both end in at least 28 zero bits in binary64.
/// Between these points rounding once to binary64 can change neither
/// the nearest binary32 nor the direction of the final increment.
/// The precision exception is certain. Leave boundary ties, exact
/// results and non-normal ranges to the full handler.
fn Code::t_math_round24(c : Code, result : Int32) -> Unit {
  c.get(result)
  c.lit(0xfffffffUL)
  c.raw(b"\x83\x50\x0d\x00")
  c.get(result)
  c.raw(b"\xbf\xb6\xbc\xad")
  c.tee(T_LEFT)
  c.lit(0x7fffffffUL)
  c.op(0x83)
  c.lit(0x00800001UL)
  c.op(0x7d)
  c.lit(0x7effffffUL)
  c.raw(b"\x5a\x0d\x00")
  c.get(T_LEFT)
  c.raw(b"\xa7\xbe\x8b\xbb")
  c.get(result)
  c.raw(b"\xbf\x99\x64\xad\x42\x09\x86\x42\x20\x84")
  c.set(T_RIGHT)
  c.get(T_LEFT)
  c.set(result)
}

///|
/// Emit the operation selected by T_DATA. A guard can still leave
/// the current arm. Nothing in the guest frame has changed yet.
fn Code::t_math_compute(c : Code, double : Bool, mixed~ : Bool = false) -> Unit {
  let x = c.slot(FP_VALUE)
  let y = c.slot(FP_VALUE + 1)
  let result = c.slot(FP_VALUE + 2)
  c.t_math_operands(double)
  c.t_math_bit(@tape.FP_REVERSE)
  c.raw(b"\x04\x40")
  c.get(x)
  c.get(y)
  c.set(x)
  c.set(y)
  c.op(0x0b)
  c.raw(b"\x02\x40")
  for kind in [@fp.MUL, @fp.ADD, @fp.SUB, @fp.DIV, @fp.SQRT] {
    c.get(T_DATA)
    c.lit(kind.to_uint64())
    c.raw(b"\x51\x04\x40")
    if mixed {
      c.fp_calculate64(2, kind, 0, 1)
    } else if double {
      c.fp_wide_result(2, kind, 0, 1, T_NEXT, final_round=true)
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
      c.set(T_RIGHT)
    }
    c.raw(b"\x0c\x01\x0b")
  }
  // A failed result guard exits its if. Only a matching opcode can
  // reach the commit below, so all other paths take the retry.
  c.raw(b"\x0c\x01\x0b")
  if mixed {
    c.t_math_round24(result)
  }
  if !double || mixed {
    // Only the current operation's flags tell us which endpoint
    // nearest selected. Combine PE with the old FSW afterwards.
    c.get(T_NEXT)
    c.raw(b"\xa7\x04\x40")
    c.get(result)
    c.get(T_RIGHT)
    c.raw(b"\x42\x20\x86\x84")
    c.get(T_DATA)
    c.op(0xa7)
    c.get(T_NEXT)
    c.with_index(0x10, T_DIRECTED)
    c.tee(T_LEFT)
    c.raw(b"\x42\x7f\x51\x0d\x01")
    c.get(T_LEFT)
    c.raw(b"\xa7\xad")
    c.set(result)
    c.get(T_LEFT)
    c.raw(b"\x42\x20\x88")
    c.set(T_RIGHT)
    c.op(0x0b)
    c.get(T_TEMP)
    c.get(T_RIGHT)
    c.op(0x84)
    c.set(T_TEMP)
  }
  // Expand into the two adjacent locals used by the stack helpers.
  c.fp_expand(T_LEFT, result, double && !mixed)
}

///|
/// Leave the last pop to the common writeback path. For FCOMPP and
/// FUCOMPP, ST(1) has already passed the peer check and becomes ST(0).
fn Code::t_math_compare(c : Code) -> Unit {
  // Operand checks are complete. Both quiet and signaling compares
  // are ordered here. EFLAGS comparisons preserve all four C bits.
  c.t_math_bit(@tape.FP_EFLAGS, shift=16)
  c.raw(b"\x04\x40")
  // t_x87_start cleared C1 in the provisional status. No stack write
  // has committed, so recover the incoming bit before rotating TOP.
  c.t_read(@ir.FSW)
  c.set(T_TEMP)
  c.fp_compare(0, 1, true, true)
  for f in [@ir.CF, @ir.PF, @ir.AF, @ir.ZF, @ir.SF, @ir.OF] {
    c.save(f, VALUE + f)
  }
  c.op(0x05)
  c.get(T_TEMP)
  c.set(VALUE + @ir.FSW)
  c.fp_compare(0, 1, false, true)
  c.get(VALUE + @ir.FSW)
  c.set(T_TEMP)
  c.op(0x0b)
  c.get(c.slot(@ir.ST))
  c.set(T_LEFT)
  c.get(c.slot(@ir.ST + 1))
  c.set(T_RIGHT)
  c.t_math_bit(@tape.FP_DROP_PAIR, shift=16)
  c.raw(b"\x04\x40")
  c.t_x87_rotate(false)
  c.t_read(@ir.FTW)
  c.set(T_MASK)
  c.get(T_SIGN)
  c.set(T_RESULT)
  c.get(c.slot(@ir.ST + 2))
  c.set(T_LEFT)
  c.get(c.slot(@ir.ST + 3))
  c.set(T_RIGHT)
  c.op(0x0b)
}

///|
/// A single guarded x87 step. Reuse the JIT emitter's bit-exact
/// conversion, normal-range exclusions and C1 residual calculation.
fn tier0_x87_arithmetic() -> Code {
  let c = Code::new(versioned=true)
  let y = c.slot(FP_VALUE + 1)
  let result = c.slot(FP_VALUE + 2)
  c.op(1)
  c.uint(result + 1 - 4)
  c.op(0x7e)
  c.raw(b"\x02\x40")
  c.t_x87_start(false, 0)
  c.get(1)
  c.set(T_PC)
  c.get(2)
  c.set(T_WORD)
  for i in 0..<2 {
    c.t_read(@ir.ST + i)
    c.set(c.slot(@ir.ST + i))
  }
  c.t_math_bit(@tape.FP_MEMORY)
  c.raw(b"\x04\x40")
  c.t_math_bit(8, shift=24)
  c.raw(b"\x04\x40")
  c.t_math_read(true, 2)
  c.set(y)
  c.fp_double_input(1, fail=2)
  c.op(0x05)
  c.t_math_read(false, 2)
  c.set(y)
  c.fp_normal(1, None, fail=2)
  c.op(0x0b)
  c.op(0x05)
  c.t_x87_peer()
  c.t_require_peer(1)
  c.t_x87_peer_read(c.slot(@ir.ST + 2), c.slot(@ir.ST + 3))
  c.op(0x0b)
  // Success from either arm goes directly to the common pop and
  // instruction commit. Failed guards leave the outer retry block.
  c.raw(b"\x02\x40")
  c.t_word(8, 15UL)
  c.tee(T_DATA)
  c.lit(@fp.CMP.to_uint64())
  c.raw(b"\x51\x04\x40")
  // FTST compares against +0. The peer currently aliases ST(0).
  c.t_math_bit(@tape.FP_TEST_ZERO, shift=16)
  c.raw(b"\x04\x40")
  c.lit(0UL)
  c.set(c.slot(@ir.ST + 2))
  c.lit(0UL)
  c.set(c.slot(@ir.ST + 3))
  c.op(0x0b)
  c.t_math_operands(true)
  c.t_math_compare()
  c.raw(b"\x0c\x01\x05")
  // Arithmetic needs masked exceptions. Keep RC alongside PC
  // until we know whether single precision can apply it directly.
  c.t_read(@ir.FCW)
  c.tee(T_NEXT)
  c.lit(0x3fUL)
  c.raw(b"\x83\x42\x3f\x52\x0d\x00")
  // At PC=24 guard single rounding. At PC=53 record PE and C1.
  // PC=64 still needs an exact operation.
  c.raw(b"\x02\x40")
  c.get(T_NEXT)
  c.lit(0xf00UL)
  c.op(0x83)
  c.tee(T_NEXT)
  c.lit(0x300UL)
  c.raw(b"\x83\x50\x04\x40")
  // An m64real with a nonzero tail cannot enter the binary32
  // path. Preserve its bits through the first operation instead.
  c.t_math_bit(8, shift=24)
  c.op(0x45)
  c.get(y)
  c.lit(0x1fffffffUL)
  c.raw(b"\x83\x50\x72\x04\x40")
  c.t_math_compute(false)
  c.raw(b"\x0c\x02\x05")
  c.t_math_compute(true, mixed=true)
  // Both success branches skip the retry. On a failed guard the
  // extra branch leaves the precision selection for the retry.
  c.raw(b"\x0c\x02\x0b\x0c\x00\x05")
  c.get(T_NEXT)
  // Only nearest PC=53 or PC=64 reaches the wide operation.
  c.lit(0x200UL)
  c.op(0x7d)
  c.lit(0x100UL)
  c.raw(b"\x56\x0d\x00")
  // T_NEXT holds the PC=64 bit through the operation. Publish
  // only PE and C1 after the last guard.
  c.get(T_NEXT)
  c.lit(0x100UL)
  c.op(0x83)
  c.set(T_NEXT)
  c.t_math_compute(true)
  c.get(T_TEMP)
  c.get(T_NEXT)
  c.lit(0x220UL)
  c.raw(b"\x83\x84")
  c.set(T_TEMP)
  c.raw(b"\x0c\x01\x0b\x0c\x01\x0b")
  // No further retries. Write the destination before a possible pop.
  c.t_math_bit(@tape.FP_PEER)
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
  c.raw(b"\x0c\x01\x0b\x0c\x01\x0b")
  c.t_math_bit(@tape.FP_DROP)
  c.raw(b"\x04\x40")
  c.t_x87_rotate(false)
  c.op(0x05)
  c.save(@ir.FTW, T_MASK)
  c.op(0x0b)
  c.t_math_bit(@tape.FP_MEMORY)
  c.raw(b"\x04\x40")
  c.save(@ir.FDP, 3)
  c.op(0x0b)
  c.t_x87_commit()
  c.raw(b"\x41\x01\x0f\x0b\x41\x00\x0b")
  c
}
