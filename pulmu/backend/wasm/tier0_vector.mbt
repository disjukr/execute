// SPDX-License-Identifier: MIT

///|
const T_VA = 24

///|
const T_VB = 25

///|
const T_VOUT = 26

///|
fn Code::t_select(c : Code, op : Int32, slow : Int32) -> Unit {
  c.t_width(24)
  if op == @tape.CMOV {
    // CMOV always reads the source. Even a false condition zero-extends
    // the old destination on a 32-bit operation.
    c.t_detail(@tape.MEMORY_RIGHT)
    c.raw(b"\x04\x7e")
    c.t_address()
    c.t_access(false, slow + 1)
    c.get(T_DATA)
    c.op(0x05)
    c.t_get(16)
    c.op(0x0b)
    c.t_get(8)
    c.t_condition(shift=44)
    c.op(0x1b)
    c.get(T_MASK)
    c.op(0x83)
  } else {
    c.t_condition(shift=44)
    c.op(0xad)
  }
  c.set(T_RESULT)
  c.t_write()
}

///|
fn Code::t_vget(c : Code, shift : Int32) -> Unit {
  c.t_slot(shift)
  c.raw(b"\xfd\x00\x03\x00")
}

///|
fn Code::t_vput(c : Code, src : Int32) -> Unit {
  c.t_slot(8)
  c.get(src)
  c.raw(b"\xfd\x0b\x03\x00")
}

///|
fn Code::t_zero_vector(c : Code) -> Unit {
  c.raw(b"\x42\x00\xfd\x12")
}

///|
/// Like the scalar move helpers, m8 and m9 return a fault address
/// (or a write alias bit) in the low lane. A split has no effects.
fn Code::t_wide(c : Code, slow : Int32, write : Bool, aligned : Bool) -> Unit {
  c.t_address()
  c.get(T_ADDR)
  c.raw(b"\x42\x0f\x83\xa7")
  if !aligned {
    c.t_detail(1)
    c.raw(b"\x45\x45\x6c")
  }
  c.raw(b"\x04\x40")
  c.get(T_ADDR)
  c.set(FAULT)
  c.lit(6UL)
  c.set(STOP)
  c.with_index(0x0c, slow + 5)
  c.op(0x0b)
  c.get(FRAME)
  c.get(T_ADDR)
  if write {
    c.t_vget(8)
    c.with_index(0x10, T_MOVE + 9)
  } else {
    c.t_zero_vector()
    c.with_index(0x10, T_MOVE + 8)
  }
  c.set(STOP)
  c.set(T_VB)
  c.get(STOP)
  c.raw(b"\x50\x45\x04\x40")
  c.get(STOP)
  c.lit(26UL)
  c.op(0x51)
  c.with_index(0x0d, slow + 1)
  c.get(T_VB)
  c.raw(b"\xfd\x1d\x00")
  c.set(FAULT)
  c.with_index(0x0c, slow + 5)
  c.op(0x0b)
  if write {
    c.get(T_VB)
    c.raw(b"\xfd\x1d\x00\x42\x09\x7e")
    c.set(STOP)
  }
}

///|
fn Code::t_vsource(c : Code, slow : Int32) -> Unit {
  c.t_detail(@tape.MEMORY_RIGHT)
  c.raw(b"\x04\x40")
  c.t_wide(slow + 1, false, true)
  c.op(0x05)
  c.t_vget(16)
  c.set(T_VB)
  c.op(0x0b)
}

///|
fn Code::t_store_lane(c : Code, convert~ : Bool = false) -> Unit {
  if convert {
    c.t_detail(8)
    c.raw(b"\x04\x40")
    c.get(T_DATA)
    c.raw(b"\xa7\xad")
    c.set(T_DATA)
    c.op(0x0b)
    c.t_detail(6)
    c.raw(b"\x04\x7f")
    c.t_detail(2)
    c.op(0x05)
  }
  c.t_word(24, 255UL)
  c.raw(b"\x42\x04\x51")
  if convert {
    c.op(0x0b)
  }
  c.raw(b"\x04\x40")
  c.t_slot(8)
  c.get(T_DATA)
  c.mem(0x3e, 2, 0)
  c.op(0x05)
  c.t_slot(8)
  c.get(T_DATA)
  c.mem(0x37, 3, 0)
  c.op(0x0b)
}

///|
fn Code::t_vector(c : Code, op : Int32, slow : Int32) -> Unit {
  match op {
    @tape.WIDE_LOAD => {
      c.t_wide(slow, false, false)
      c.t_vput(T_VB)
    }
    @tape.WIDE_STORE => c.t_wide(slow, true, false)
    @tape.WIDE_COPY => {
      c.t_vget(16)
      c.set(T_VB)
      c.t_vput(T_VB)
    }
    @tape.LANE_LOAD | @tape.LANE_COPY => {
      if op == @tape.LANE_LOAD {
        c.t_address()
        c.t_access(false, slow)
      } else {
        c.t_get(16)
        c.set(T_DATA)
        c.t_detail(1)
        c.raw(b"\x04\x40")
      }
      c.t_slot(8)
      c.t_zero_vector()
      c.raw(b"\xfd\x0b\x03\x00")
      if op == @tape.LANE_COPY {
        c.op(0x0b)
      }
      c.t_store_lane()
    }
    @tape.SHUFFLE => {
      // Byte indices <16 address the old dst. The other 16 address
      // src. Swizzling out-of-range bytes gives zero on both sides.
      c.t_vget(8)
      c.t_operand(1)
      c.raw(b"\xfd\x12")
      c.t_operand(2)
      c.raw(b"\xfd\x1e\x01")
      c.tee(T_VA)
      c.raw(b"\xfd\x0e")
      c.t_vget(16)
      c.get(T_VA)
      c.raw(b"\x41\x10\xfd\x0f\xfd\x71\xfd\x0e\xfd\x50")
      c.set(T_VOUT)
      c.t_vput(T_VOUT)
    }
    @tape.VECTOR_LOGIC => {
      c.t_vsource(slow)
      c.t_vget(8)
      c.set(T_VA)
      for i in 0..<4 {
        if i < 3 {
          c.t_word(44, 3UL)
          c.lit(i.to_uint64())
          c.raw(b"\x51\x04\x7b")
        }
        c.get(if i == 3 { T_VB } else { T_VA })
        c.get(if i == 3 { T_VA } else { T_VB })
        c.with_index(0xfd, [0x51, 0x4e, 0x50, 0x4f][i])
        if i < 3 {
          c.op(0x05)
        }
      }
      c.raw(b"\x0b\x0b\x0b")
      c.set(T_VOUT)
      c.t_vput(T_VOUT)
    }
    _ => abort("bad Tier 0 vector opcode")
  }
}

///|
fn Code::t_fast_packed(c : Code, slow : Int32) -> Unit {
  // The same rounding, exception and lane guards as the compiler.
  c.get(T_TEMP)
  c.lit(0x7000UL)
  c.op(0x83)
  c.lit(0x1000UL)
  c.raw(b"\x51\x04\x40")
  // The tape contains a full evaluator descriptor for binary64,
  // and just the operation number for binary32.
  c.t_word(24, 255UL)
  c.raw(b"\x42\x08\x51\x04\x40")
  for wide in [true, false] {
    if !wide {
      c.op(0x05)
    }
    for op in [@fp.ADD, @fp.SUB, @fp.MUL, @fp.DIV, @fp.SQRT] {
      let code = if wide {
        @fp.code(op, @fp.F64, @fp.F64, @fp.F64, sse=true)
      } else {
        op
      }
      fn left() -> Unit {
        c.get(T_VA)
      }
      fn right() -> Unit {
        c.get(T_VB)
      }
      c.t_operand(2)
      c.lit(code.to_uint64())
      c.raw(b"\x51\x04\x40")
      if wide {
        c.checked_float2(op, left, right, false, T_VOUT)
      } else {
        c.checked_float4(op, left, right, false, T_VOUT)
      }
      c.raw(b"\x45\x04\x40")
      // A masked, already set PE cannot change. Otherwise detect the
      // first inexact lane before publishing the complete vector.
      c.get(T_TEMP)
      c.raw(b"\x42\x20\x83\x50\x04\x40")
      if wide {
        c.inexact_float2(op, left, right, T_VOUT)
      } else {
        c.inexact_float4(op, left, right, T_VOUT)
      }
      c.raw(b"\x04\x40")
      c.get(FRAME)
      c.get(T_TEMP)
      c.raw(b"\x42\x20\x84")
      c.mem(0x37, 3, @ir.MXCSR * 8)
      c.raw(b"\x0b\x0b")
      c.t_vput(T_VOUT)
      c.with_index(0x0c, slow + 5)
      c.raw(b"\x0b\x0b")
    }
  }
  c.raw(b"\x0b\x0b")
}

///|
fn Code::t_scalar_source(c : Code, slow : Int32) -> Unit {
  c.t_width(24)
  c.t_detail(@tape.MEMORY_RIGHT)
  c.raw(b"\x04\x40")
  c.t_address()
  c.t_access(false, slow + 1)
  c.op(0x05)
  c.t_get(16)
  c.get(T_MASK)
  c.op(0x83)
  c.set(T_DATA)
  c.op(0x0b)
}

///|
/// Quiet comparisons raise invalid only for a signalling NaN. Inspect
/// the original bits before any host floating-point operation. Publish
/// all six arithmetic flags only after the MXCSR trap check succeeds.
fn Code::t_compare(c : Code, slow : Int32) -> Unit {
  c.t_scalar_source(slow)
  c.t_get(8)
  c.set(T_LEFT)
  c.get(T_SIGN)
  c.raw(b"\x42\x1f\x51\x04\x40")
  for width in [32, 64] {
    if width == 64 {
      c.op(0x05)
    }
    let inf = if width == 32 { 0x7f800000UL } else { 0x7ff0000000000000UL }
    let quiet = if width == 32 { 1UL << 22 } else { 1UL << 51 }
    for (src, dest) in [(T_LEFT, T_KIND), (T_DATA, T_RIGHT)] {
      c.get(src)
      c.lit(@ir.mask(width - 1))
      c.op(0x83)
      c.lit(inf)
      c.raw(b"\x56\xad")
      c.set(dest)
    }
    c.get(T_KIND)
    c.get(T_RIGHT)
    c.op(0x84)
    c.tee(T_CARRY)
    c.raw(b"\xa7\x04\x40")
    c.t_detail(1)
    c.raw(b"\x04\x7f")
    for (src, is_nan) in [(T_LEFT, T_KIND), (T_DATA, T_RIGHT)] {
      c.get(src)
      c.lit(quiet)
      c.raw(b"\x83\x50")
      c.get(is_nan)
      c.raw(b"\xa7\x71")
    }
    c.raw(b"\x72\x05\x41\x01\x0b\x04\x40")
    c.t_read(@ir.MXCSR)
    c.tee(T_TEMP)
    c.lit(128UL)
    c.raw(b"\x83\x50\x04\x40")
    c.lit(19UL)
    c.set(STOP)
    c.get(T_PC)
    c.set(FAULT)
    c.with_index(0x0c, slow + 8)
    c.op(0x0b)
    c.get(FRAME)
    c.get(T_TEMP)
    c.raw(b"\x42\x01\x84")
    c.mem(0x37, 3, @ir.MXCSR * 8)
    c.raw(b"\x0b\x05")
    // Ordered operands can raise DE, unless DAZ substitutes zero.
    // Reuse the NaN predicates now that we know both were clear.
    for (src, denormal) in [(T_LEFT, T_KIND), (T_DATA, T_RIGHT)] {
      c.get(src)
      c.lit(@ir.mask(width - 1))
      c.raw(b"\x83\x42\x01\x7d")
      c.lit(2UL * quiet - 1UL)
      c.raw(b"\x54\xad")
      c.set(denormal)
    }
    c.get(T_KIND)
    c.get(T_RIGHT)
    c.raw(b"\x84\xa7\x04\x40")
    c.t_read(@ir.MXCSR)
    c.tee(T_TEMP)
    c.lit(0x140UL)
    c.raw(b"\x83\x50\x04\x40")
    c.lit(19UL)
    c.set(STOP)
    c.get(T_PC)
    c.set(FAULT)
    c.with_index(0x0c, slow + 8)
    c.op(0x0b)
    c.get(T_TEMP)
    c.lit(64UL)
    c.raw(b"\x83\x50\x04\x40")
    c.get(FRAME)
    c.get(T_TEMP)
    c.raw(b"\x42\x02\x84")
    c.mem(0x37, 3, @ir.MXCSR * 8)
    c.op(0x05)
    for (src, denormal) in [(T_LEFT, T_KIND), (T_DATA, T_RIGHT)] {
      c.lit(0UL)
      c.get(src)
      c.get(denormal)
      c.raw(b"\xa7\x1b")
      c.set(src)
    }
    c.raw(b"\x0b\x0b\x0b")
    for (flag, predicate) in [(@ir.ZF, 0), (@ir.CF, 2)] {
      c.get(FRAME)
      c.get(T_CARRY)
      for input in [T_LEFT, T_DATA] {
        c.get(input)
        if width == 32 {
          c.raw(b"\xa7\xbe")
        } else {
          c.op(0xbf)
        }
      }
      c.op((if width == 32 { 0x5b } else { 0x61 }) + predicate)
      c.raw(b"\xad\x84")
      c.mem(0x37, 3, flag * 8)
    }
  }
  c.op(0x0b)
  c.save(@ir.PF, T_CARRY)
  c.t_clear(@ir.OF)
  c.t_clear(@ir.AF)
  c.t_clear(@ir.SF)
}

///|
fn Code::t_float(c : Code, packed : Bool, slow : Int32) -> Unit {
  c.t_read(@ir.MXCSR)
  c.set(T_TEMP)
  if packed {
    c.t_vsource(slow)
    c.get(T_VB)
    c.t_vget(8)
    c.t_detail(1)
    c.op(0x1b)
    c.set(T_VA)
    c.t_fast_packed(slow)
    c.t_operand(2)
    c.raw(b"\xa7\x41\x7f\x73")
    for src in [T_VA, T_VB] {
      c.get(src)
      c.raw(b"\xfd\x1d\x00")
      c.get(src)
      c.raw(b"\xfd\x1d\x01")
    }
  } else {
    c.t_scalar_source(slow)
    c.t_operand(2)
    c.op(0xa7)
    c.get(T_DATA)
    c.t_get(8)
    c.get(T_MASK)
    c.op(0x83)
    c.t_detail(1)
    c.op(0x1b)
    c.lit(0UL)
    c.get(T_DATA)
    c.lit(0UL)
  }
  c.get(T_TEMP)
  c.with_index(0x10, T_FLOAT)
  c.set(T_DATA)
  c.with_index(0x10, T_STATUS)
  c.tee(T_RESULT)
  c.get(T_TEMP)
  c.raw(b"\x42\x07\x88\x42\x3f\x85\x83\xa7\x04\x40")
  c.lit(19UL)
  c.set(STOP)
  c.get(T_PC)
  c.set(FAULT)
  c.with_index(0x0c, slow + 5)
  c.op(0x0b)
  c.get(FRAME)
  c.get(T_TEMP)
  c.get(T_RESULT)
  c.op(0x84)
  c.mem(0x37, 3, @ir.MXCSR * 8)
  if packed {
    c.get(T_DATA)
    c.raw(b"\xfd\x12")
    c.with_index(0x10, T_UPPER)
    c.raw(b"\xfd\x1e\x01")
    c.set(T_VOUT)
    c.t_vput(T_VOUT)
  } else {
    c.t_store_lane(convert=true)
  }
}
