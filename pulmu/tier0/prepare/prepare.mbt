// SPDX-License-Identifier: MIT

///|
fn prepared_address(a : @x86.Address) -> Bool {
  (a.address_bits == 64 && a.segment is Flat) ||
  (a.address_bits == 32 && a.segment != Flat && a.base < 8)
}

///|
/// Flat GPRs use 0..15 and segmented GPRs use 16..23. Both keep
/// their frame slot in the low nibble. Codes 24 and 25 omit the base.
/// Bit 5 signals an index. The shift and slot occupy the next six bits.
fn mode(a : @x86.Address) -> Int32 {
  let base = if a.address_bits == 32 {
    if a.base < 0 {
      @tape.NO_BASE32
    } else {
      @tape.BASE32 | a.base
    }
  } else if a.base < 0 || a.base == @ir.PC {
    // RIP already contributes the next PC to the bias.
    @tape.NO_BASE64
  } else {
    a.base
  }
  if a.index < 0 {
    base
  } else {
    base | 32 | (a.index << 6) | (a.shift << 10)
  }
}

///|
fn segmented_bias(slot : Int32, d : UInt64) -> UInt64 {
  (slot.to_uint64() << 35) | (d & 0xffffffffUL)
}

///|
fn bias(a : @x86.Address, next : UInt64) -> UInt64 {
  let d = a.displacement.to_int64().reinterpret_as_uint64()
  if a.address_bits == 32 && @ir.segment_slot(a.segment) is Some(slot) {
    // Only the low dword contributes to the wrapped offset. The
    // other half encodes the frame offset, never the current base.
    return segmented_bias(slot, d)
  }
  if a.base == @ir.PC {
    next + d
  } else {
    d
  }
}

///|
fn encode_integer(
  ins : @x86.Instruction,
  next : UInt64,
  opcode : Int32,
  operation : Int32,
  lhs : @x86.Operand,
  rhs : @x86.Operand,
  updates~ : Bool = false,
) -> (UInt64, UInt64, UInt64) {
  let opcode = if updates &&
    opcode == @tape.ALU &&
    ins.bits == 32 &&
    lhs is Mem(_) &&
    rhs is (Imm(_) | Reg(_)) &&
    (operation & @tape.FLAGS_ONLY) == 0 {
    @tape.UPDATE32
  } else {
    opcode
  }
  let mut detail = operation
  let mut base = 0
  let mut displacement = 0UL
  let mut immediate = 0UL
  let general = (@tape.encode(@tape.HANDLER, ins.len), 0UL, 0UL)
  let a = match lhs {
    Reg(i) => i
    High(i) => {
      detail = detail | @tape.HIGH_LEFT
      i
    }
    Mem(addr) if prepared_address(addr) &&
      (opcode == @tape.UPDATE32 || (operation & @tape.FLAGS_ONLY) != 0) => {
      detail = detail | @tape.MEMORY_LEFT
      base = mode(addr)
      displacement = bias(addr, next)
      0
    }
    _ => return general
  }
  let b = match rhs {
    Reg(i) => i
    High(i) => {
      detail = detail | @tape.HIGH_RIGHT
      i
    }
    Imm(x) => {
      detail = detail | @tape.IMMEDIATE
      immediate = x
      0
    }
    Mem(addr) if prepared_address(addr) => {
      detail = detail | @tape.MEMORY_RIGHT
      base = mode(addr)
      displacement = bias(addr, next)
      0
    }
    _ => return general
  }
  (
    @tape.encode(
      opcode,
      ins.len,
      a~,
      b~,
      mode=base,
      width=ins.bits / 8,
      detail~,
    ),
    displacement,
    immediate,
  )
}

///|
fn encode_scalar(
  op : Int32,
  n : Int32,
  dst : Int32,
  src : @x86.Operand,
  next : UInt64,
  bytes : Int32,
  detail : Int32,
  aux : UInt64,
) -> (UInt64, UInt64, UInt64) {
  match src {
    Xmm(j) =>
      (
        @tape.encode(op, n, a=dst, b=@ir.XMM + j * 2, width=bytes, detail~),
        0UL,
        aux,
      )
    Reg(j) => (@tape.encode(op, n, a=dst, b=j, width=bytes, detail~), 0UL, aux)
    Mem(addr) if prepared_address(addr) =>
      (
        @tape.encode(
          op,
          n,
          a=dst,
          mode=mode(addr),
          width=bytes,
          detail=detail | @tape.MEMORY_RIGHT,
        ),
        bias(addr, next),
        aux,
      )
    _ => (@tape.encode(@tape.HANDLER, n), 0UL, 0UL)
  }
}

///|
pub fn encode(
  ins : @x86.Instruction,
  next : UInt64,
  pe32~ : Bool,
  cached~ : Bool,
) -> (UInt64, UInt64, UInt64) {
  let n = ins.len
  let general = (@tape.encode(@tape.HANDLER, n), 0UL, 0UL)
  if ins.locked {
    return general
  }
  match ins.op {
    // Keep the normal bound handler as a one-element fallback. Only
    // a whole block consisting of this REP can acquire a window.
    StringOp(kind, 32, seg, rep) if pe32 &&
      rep != 0 &&
      ins.bits is (8 | 16 | 32) &&
      (kind == Stos || (kind == Movs && seg == DS)) => {
      let descriptor = (ins.bits / 8) |
        (if kind == Movs { @tape.REP_COPY } else { 0 })
      (@tape.encode(@tape.HANDLER, n, width=descriptor), 0UL, 0UL)
    }
    WaitFpu if pe32 => (@tape.encode(@tape.FWAIT, n), 0UL, 0UL)
    FloatControl(Mem(a), load, simd) if pe32 && prepared_address(a) =>
      (
        @tape.encode(
          if load {
            @tape.CONTROL_LOAD
          } else {
            @tape.CONTROL_STORE
          },
          n,
          a=if simd { @ir.MXCSR } else { @ir.FCW },
          mode=mode(a),
          width=if simd { 4 } else { 2 },
        ),
        bias(a, next),
        0UL,
      )
    X87(Status(Mem(a)), _) if pe32 && prepared_address(a) =>
      (
        @tape.encode(@tape.CONTROL_STORE, n, a=@ir.FSW, mode=mode(a), width=2),
        bias(a, next),
        0UL,
      )
    X87(Status(Reg(0)), code) if pe32 =>
      (@tape.encode(@tape.X87_REG, n, a=@tape.FP_STATUS, detail=code), 0UL, 0UL)
    X87(Load(Stack(i)), code) if pe32 =>
      (
        @tape.encode(@tape.X87_REG, n, a=@tape.FP_DUP, b=i * 2, detail=code),
        0UL,
        0UL,
      )
    X87(Load(Constant(i)), code) if pe32 && i is (0 | 6) =>
      (
        @tape.encode(
          @tape.X87_REG,
          n,
          a=if i == 0 { @tape.FP_ONE } else { @tape.FP_ZERO },
          detail=code,
        ),
        0UL,
        0UL,
      )
    X87(Sign(abs), code) if pe32 =>
      (
        @tape.encode(
          @tape.X87_REG,
          n,
          a=if abs { @tape.FP_ABS } else { @tape.FP_SIGN },
          detail=code,
        ),
        0UL,
        0UL,
      )
    X87(Exchange(i), code) if pe32 =>
      (
        @tape.encode(@tape.X87_REG, n, a=@tape.FP_SWAP, b=i * 2, detail=code),
        0UL,
        0UL,
      )
    X87(Store(Stack(i), pop, false), code) if pe32 =>
      (
        @tape.encode(
          @tape.X87_REG,
          n,
          a=if pop { @tape.FP_POP } else { @tape.FP_PUT },
          b=i * 2,
          detail=code,
        ),
        0UL,
        0UL,
      )
    X87(Compare(src, n_pop, _, integer), code) if pe32 => {
      // Both ordered compares have identical results on normal
      // numbers and zeros. Special inputs retry the original opcode.
      let operation = @fp.CMP | (if n_pop > 0 { @tape.FP_DROP } else { 0 })
      let flags = (if integer { @tape.FP_EFLAGS } else { 0 }) |
        (if n_pop == 2 { @tape.FP_DROP_PAIR } else { 0 })
      match src {
        Stack(i) =>
          (
            @tape.encode(
              @tape.X87_ARITH,
              n,
              a=operation,
              b=flags | (i * 2),
              detail=code,
            ),
            0UL,
            0UL,
          )
        Constant(6) =>
          (
            @tape.encode(
              @tape.X87_ARITH,
              n,
              a=operation,
              b=@tape.FP_TEST_ZERO,
              detail=code,
            ),
            0UL,
            0UL,
          )
        Real(a, fmt) if cached &&
          fmt is (@fp.F32 | @fp.F64) &&
          prepared_address(a) =>
          (
            @tape.encode(
              @tape.X87_ARITH,
              n,
              a=operation | @tape.FP_MEMORY,
              mode=mode(a),
              width=if fmt == @fp.F64 { 8 } else { 4 },
              detail=code,
            ),
            bias(a, next),
            0UL,
          )
        _ => general
      }
    }
    X87(Arithmetic(kind, dst, src, reverse, pop), code) if pe32 &&
      kind is (@fp.ADD | @fp.SUB | @fp.MUL | @fp.DIV | @fp.SQRT) => {
      let order = if reverse != (dst != 0) { @tape.FP_REVERSE } else { 0 }
      let result = if dst != 0 { @tape.FP_PEER } else { 0 }
      let operation = kind |
        result |
        order |
        (if pop { @tape.FP_DROP } else { 0 })
      match src {
        Stack(i) if dst == 0 || i == 0 =>
          (
            @tape.encode(
              @tape.X87_ARITH,
              n,
              a=operation,
              b=(i + dst) * 2,
              detail=code,
            ),
            0UL,
            0UL,
          )
        Real(a, fmt) if cached &&
          fmt is (@fp.F32 | @fp.F64) &&
          dst == 0 &&
          !pop &&
          prepared_address(a) =>
          (
            @tape.encode(
              @tape.X87_ARITH,
              n,
              a=operation | @tape.FP_MEMORY,
              mode=mode(a),
              width=if fmt == @fp.F64 { 8 } else { 4 },
              detail=code,
            ),
            bias(a, next),
            0UL,
          )
        _ => general
      }
    }
    // Keep the original 11 FOP bits even when a different ModR/M
    // byte selects the same memory operation. The low slot indicates
    // a pop after a successful store.
    X87(Load(Real(a, fmt)), code) if pe32 &&
      fmt is (@fp.F32 | @fp.F64 | @fp.I32) &&
      prepared_address(a) => {
      let op = match fmt {
        @fp.F32 => @tape.FLD32
        @fp.F64 => @tape.FLD64
        _ => @tape.FILD32
      }
      (
        @tape.encode(
          op,
          n,
          mode=mode(a),
          width=if fmt == @fp.F64 { 8 } else { 4 },
          detail=code,
        ),
        bias(a, next),
        0UL,
      )
    }
    X87(Store(Real(a, fmt), pop, truncate), code) if pe32 &&
      fmt is (@fp.I16 | @fp.I32 | @fp.I64) &&
      prepared_address(a) => {
      let width = match fmt {
        @fp.I16 => 2
        @fp.I32 => 4
        _ => 8
      }
      (
        @tape.encode(
          @tape.FIST,
          n,
          a=pop.to_int() | (truncate.to_int() << 1),
          mode=mode(a),
          width~,
          detail=code,
        ),
        bias(a, next),
        (1UL << (8 * width - 1)) - 1UL,
      )
    }
    X87(Store(Real(a, fmt), pop, false), code) if pe32 &&
      fmt is (@fp.F32 | @fp.F64) &&
      prepared_address(a) =>
      (
        @tape.encode(
          if fmt == @fp.F64 {
            @tape.FST64
          } else {
            @tape.FST32
          },
          n,
          a=pop.to_int(),
          mode=mode(a),
          width=if fmt == @fp.F64 { 8 } else { 4 },
          detail=code,
        ),
        bias(a, next),
        0UL,
      )
    SignedProduct(Reg(dst), Reg(lhs), Reg(rhs)) =>
      (
        @tape.encode(
          @tape.PRODUCT,
          n,
          a=dst,
          b=lhs,
          width=ins.bits / 8,
          detail=rhs,
        ),
        0UL,
        0UL,
      )
    SignedProduct(Reg(dst), Reg(lhs), Imm(x)) =>
      (
        @tape.encode(
          @tape.PRODUCT,
          n,
          a=dst,
          b=lhs,
          width=ins.bits / 8,
          detail=@tape.IMMEDIATE,
        ),
        0UL,
        x,
      )
    SignedProduct(Reg(dst), Reg(lhs), Mem(addr)) if prepared_address(addr) =>
      (
        @tape.encode(
          @tape.PRODUCT,
          n,
          a=dst,
          b=lhs,
          width=ins.bits / 8,
          mode=mode(addr),
          detail=@tape.MEMORY_RIGHT,
        ),
        bias(addr, next),
        0UL,
      )
    SignedProduct(Reg(dst), Mem(addr), Imm(x)) if prepared_address(addr) =>
      (
        @tape.encode(
          @tape.PRODUCT,
          n,
          a=dst,
          width=ins.bits / 8,
          mode=mode(addr),
          detail=@tape.MEMORY_LEFT | @tape.IMMEDIATE,
        ),
        bias(addr, next),
        x,
      )
    CompareFloat(i, src, quiet) =>
      encode_scalar(
        @tape.COMPARE_FLOAT,
        n,
        @ir.XMM + 2 * i,
        src,
        next,
        ins.bits / 8,
        quiet.to_int(),
        0UL,
      )
    Convert(dst, src, from, to, 1, truncate) if from
      is (@fp.F32 | @fp.F64 | @fp.I32 | @fp.I64) &&
      to is (@fp.F32 | @fp.F64 | @fp.I32 | @fp.I64) => {
      let dest = match dst {
        Xmm(i) => @ir.XMM + 2 * i
        Reg(i) => i
        _ => return general
      }
      let code = @fp.code(
        if truncate {
          @fp.TRUNCATE
        } else {
          @fp.COPY
        },
        from,
        from,
        to,
        sse=true,
      )
      let bytes = if from is (@fp.F32 | @fp.I32) { 4 } else { 8 }
      // Read both inputs from src. Preserve the upper XMM lanes, or
      // zero-extend a dword converted to an integer register.
      let detail = 1 |
        (if to == @fp.F32 { 2 } else { 4 }) |
        (if to == @fp.I32 { 8 } else { 0 })
      encode_scalar(
        @tape.FLOAT,
        n,
        dest,
        src,
        next,
        bytes,
        detail,
        code.to_uint64(),
      )
    }
    System(event) if event != InterruptOverflow =>
      (@tape.encode(@tape.SYSTEM, n), event.code().to_uint64(), 0UL)
    Ud2 => (@tape.encode(@tape.TRAP, n), 23UL, 0UL)
    MoveIf(cc, Reg(i), Reg(j)) =>
      (
        @tape.encode(@tape.CMOV, n, a=i, b=j, width=ins.bits / 8, detail=cc),
        0UL,
        0UL,
      )
    MoveIf(cc, Reg(i), Mem(a)) if prepared_address(a) =>
      (
        @tape.encode(
          @tape.CMOV,
          n,
          a=i,
          width=ins.bits / 8,
          mode=mode(a),
          detail=cc | @tape.MEMORY_RIGHT,
        ),
        bias(a, next),
        0UL,
      )
    SetIf(cc, Reg(i) | High(i) as dst) =>
      (
        @tape.encode(
          @tape.SETCC,
          n,
          a=i,
          width=1,
          detail=cc | (if dst is High(_) { @tape.HIGH_LEFT } else { 0 }),
        ),
        0UL,
        0UL,
      )
    ScalarMove(Xmm(i), Xmm(j), clear) =>
      (
        @tape.encode(
          @tape.LANE_COPY,
          n,
          a=@ir.XMM + i * 2,
          b=@ir.XMM + j * 2,
          width=ins.bits / 8,
          detail=clear.to_int(),
        ),
        0UL,
        0UL,
      )
    Move(Xmm(i), Reg(j)) =>
      (
        @tape.encode(
          @tape.LANE_COPY,
          n,
          a=@ir.XMM + i * 2,
          b=j,
          width=ins.bits / 8,
          detail=1,
        ),
        0UL,
        0UL,
      )
    Shuffle(Xmm(i), Xmm(j), lo, hi) =>
      (
        @tape.encode(@tape.SHUFFLE, n, a=@ir.XMM + i * 2, b=@ir.XMM + j * 2),
        lo & 0x1f1f1f1f1f1f1f1fUL,
        hi & 0x1f1f1f1f1f1f1f1fUL,
      )
    FloatMath(op, i, src, scalar) => {
      // Four singles carry the operation alone. Two doubles share
      // the explicit binary64 descriptor with their scalar IR lanes.
      let desc = if scalar || ins.bits == 64 {
        @ir.scalar_arithmetic(op, ins.bits)
      } else {
        @ir.packed_arithmetic(op, ins.bits)
      }
      guard desc is Some(code) else { return general }
      let opcode = if scalar { @tape.FLOAT } else { @tape.FLOAT4 }
      let detail = (op is FSqrt).to_int()
      let dst = @ir.XMM + i * 2
      encode_scalar(
        opcode,
        n,
        dst,
        src,
        next,
        ins.bits / 8,
        detail,
        code.to_uint64(),
      )
    }
    PackedOp(op, i, src) if op is (Xor | And | Or | AndNot) => {
      let detail = match op {
        Xor => 0
        And => 1
        Or => 2
        _ => 3
      }
      let dst = @ir.XMM + i * 2
      match src {
        Xmm(j) =>
          (
            @tape.encode(
              @tape.VECTOR_LOGIC,
              n,
              a=dst,
              b=@ir.XMM + j * 2,
              detail~,
            ),
            0UL,
            0UL,
          )
        Mem(addr) if prepared_address(addr) =>
          (
            @tape.encode(
              @tape.VECTOR_LOGIC,
              n,
              a=dst,
              mode=mode(addr),
              detail=detail | @tape.MEMORY_RIGHT,
            ),
            bias(addr, next),
            0UL,
          )
        _ => general
      }
    }
    Binary(Test, Reg(i), Reg(j)) if i == j =>
      (@tape.encode(@tape.TEST_REG, n, a=i, width=ins.bits / 8), 0UL, 0UL)
    Binary(Cmp, Reg(i), Imm(0UL)) =>
      (@tape.encode(@tape.TEST_REG, n, a=i, width=ins.bits / 8), 0UL, 0UL)
    Binary(op, lhs, rhs) => {
      let detail = match op {
        Add => @tape.ADD
        Sub => @tape.SUB
        Adc => @tape.ADD | @tape.USE_CF
        Sbb => @tape.SUB | @tape.USE_CF
        And => @tape.AND
        Test => @tape.AND | @tape.FLAGS_ONLY
        Cmp => @tape.SUB | @tape.FLAGS_ONLY
        Or => @tape.OR
        Xor => @tape.XOR
        _ => return general
      }
      encode_integer(
        ins,
        next,
        @tape.ALU,
        detail,
        lhs,
        rhs,
        updates=pe32 && cached,
      )
    }
    Unary(op, dst) => {
      let detail = match op {
        Inc => @tape.ADD | @tape.KEEP_CF
        Dec => @tape.SUB | @tape.KEEP_CF
        Not => @tape.XOR | @tape.KEEP_FLAGS
        Neg => @tape.SUB | @tape.NEGATE
        _ => return general
      }
      let x = if op is Not { @ir.mask(ins.bits) } else { 1UL }
      encode_integer(
        ins,
        next,
        @tape.ALU,
        detail,
        dst,
        Imm(x),
        updates=pe32 && cached,
      )
    }
    Shift(kind, dst, count, None) if kind is (Left | Right | Arithmetic) => {
      let detail = match kind {
        Left => 0
        Right => 1
        _ => 2
      }
      encode_integer(ins, next, @tape.SHIFT, detail, dst, count)
    }
    Jump(d) =>
      (
        @tape.encode(@tape.GO, n),
        next + d.to_int64().reinterpret_as_uint64(),
        0UL,
      )
    JumpIf(cc, d) =>
      (
        @tape.encode(@tape.BRANCH, n, a=cc),
        next + d.to_int64().reinterpret_as_uint64(),
        0UL,
      )
    Call(d) if ins.bits == 32 =>
      (
        @tape.encode(@tape.CALL32, n),
        (next + d.to_int64().reinterpret_as_uint64()) & 0xffffffffUL,
        0UL,
      )
    Ret(delta) if ins.bits == 32 =>
      (@tape.encode(@tape.RETURN32, n), (delta + 4).to_uint64(), 0UL)
    Indirect(Reg(i), call) if ins.bits == 32 =>
      (
        @tape.encode(
          if call {
            @tape.PUSH_IP32
          } else {
            @tape.INDIRECT32
          },
          n,
          a=i,
        ),
        0UL,
        0UL,
      )
    Indirect(Mem(a), call) if ins.bits == 32 && prepared_address(a) =>
      (
        @tape.encode(
          if call {
            @tape.CALL_MEM32
          } else {
            @tape.INDIRECT_MEM32
          },
          n,
          mode=mode(a),
        ),
        bias(a, next),
        0UL,
      )
    Push(Imm(x)) if ins.bits == 32 =>
      (@tape.encode(@tape.PUSH_IMM32, n), x & 0xffffffffUL, 0UL)
    Push(Mem(a)) if ins.bits == 32 && prepared_address(a) =>
      (@tape.encode(@tape.PUSH_MEM32, n, mode=mode(a)), bias(a, next), 0UL)
    Push(Reg(i)) if ins.bits == 32 =>
      (@tape.encode(@tape.PUSH32, n, a=i), 0UL, 0UL)
    Pop(Reg(i)) if ins.bits == 32 =>
      (@tape.encode(@tape.POP32, n, a=i), 4UL, 0UL)
    Call(d) if ins.bits == 64 =>
      (
        @tape.encode(@tape.CALL, n),
        next + d.to_int64().reinterpret_as_uint64(),
        0UL,
      )
    Ret(delta) if ins.bits == 64 =>
      (@tape.encode(@tape.RETURN, n), (delta + 8).to_uint64(), 0UL)
    Indirect(Reg(i), call) if ins.bits == 64 =>
      (
        @tape.encode(if call { @tape.PUSH_IP } else { @tape.INDIRECT }, n, a=i),
        0UL,
        0UL,
      )
    Indirect(Mem(a), call) if ins.bits == 64 && prepared_address(a) =>
      (
        @tape.encode(
          if call {
            @tape.CALL_MEM
          } else {
            @tape.INDIRECT_MEM
          },
          n,
          mode=mode(a),
        ),
        bias(a, next),
        0UL,
      )
    Nop => (@tape.encode(@tape.NOP, n), 0UL, 0UL)
    Push(Reg(i)) if ins.bits == 64 =>
      (@tape.encode(@tape.PUSH, n, a=i), 0UL, 0UL)
    Pop(Reg(i)) if ins.bits == 64 => (@tape.encode(@tape.POP, n, a=i), 8UL, 0UL)
    Lea(Reg(i), addr) if ins.bits >= 32 && addr.address_bits >= 32 => {
      // LEA ignores segment bases. Apply both width limits at the write.
      let plain = { ..addr, segment: Flat, address_bits: 64, }
      (
        @tape.encode(@tape.ADDR, n, a=i, mode=mode(plain)),
        bias(plain, next),
        @ir.mask(ins.bits.min(addr.address_bits)),
      )
    }
    VectorMove(Xmm(i), Xmm(j), _) =>
      (
        @tape.encode(@tape.WIDE_COPY, n, a=@ir.XMM + 2 * i, b=@ir.XMM + 2 * j),
        0UL,
        0UL,
      )
    VectorMove(Xmm(i), Mem(addr), aligned)
    | VectorMove(Mem(addr), Xmm(i), aligned) if prepared_address(addr) => {
      let op = if ins.op is VectorMove(Mem(_), _, _) {
        @tape.WIDE_STORE
      } else {
        @tape.WIDE_LOAD
      }
      (
        @tape.encode(
          op,
          n,
          a=@ir.XMM + 2 * i,
          mode=mode(addr),
          detail=aligned.to_int(),
        ),
        bias(addr, next),
        0UL,
      )
    }
    Move(Xmm(i), Mem(addr)) | ScalarMove(Xmm(i), Mem(addr), _) if prepared_address(
        addr,
      ) =>
      (
        @tape.encode(
          @tape.LANE_LOAD,
          n,
          a=@ir.XMM + 2 * i,
          mode=mode(addr),
          width=ins.bits / 8,
        ),
        bias(addr, next),
        0UL,
      )
    Move(Mem(addr), Xmm(i)) | ScalarMove(Mem(addr), Xmm(i), _) if prepared_address(
        addr,
      ) =>
      (
        @tape.encode(
          @tape.STORE,
          n,
          a=@ir.XMM + 2 * i,
          mode=mode(addr),
          width=ins.bits / 8,
        ),
        bias(addr, next),
        0UL,
      )
    MoveOffset(offset, segment, store) if segment != Flat &&
      offset <= 0xffffffffUL => {
      // A0..A3 encode the displacement without ModRM. It has already
      // been zero-extended by the decoder, including a 16-bit moffs.
      let addr : @x86.Address = {
        base: -1,
        index: -1,
        shift: 0,
        displacement: offset.to_int(),
        address_bits: 32,
        segment,
      }
      if store {
        (
          @tape.encode(@tape.STORE, n, a=0, mode=mode(addr), width=ins.bits / 8),
          bias(addr, next),
          0UL,
        )
      } else {
        field(ins, 0, false, Mem(addr), next, ins.bits, false)
      }
    }
    Move(Mem(addr), Reg(i) | High(i) as src) if prepared_address(addr) =>
      (
        @tape.encode(
          @tape.STORE,
          n,
          a=i,
          mode=mode(addr),
          width=ins.bits / 8,
          detail=if src is High(_) { 8 } else { 0 },
        ),
        bias(addr, next),
        0UL,
      )
    Move(Mem(addr), Imm(x)) if prepared_address(addr) =>
      (
        @tape.encode(@tape.STORE_IMM, n, mode=mode(addr), width=ins.bits / 8),
        bias(addr, next),
        x & @ir.mask(ins.bits),
      )
    Move(Reg(i), Xmm(j)) =>
      (
        @tape.encode(@tape.COPY, n, a=i, b=@ir.XMM + 2 * j),
        @ir.mask(ins.bits),
        0UL,
      )
    Move(Reg(i), Reg(j)) if ins.bits >= 32 =>
      (@tape.encode(@tape.COPY, n, a=i, b=j), @ir.mask(ins.bits), 0UL)
    Move(Reg(i), Imm(x)) if ins.bits >= 32 =>
      (@tape.encode(@tape.SET, n, a=i), x & @ir.mask(ins.bits), 0UL)
    Move(Reg(i) | High(i) as dst, src) =>
      field(ins, i, dst is High(_), src, next, ins.bits, false)
    Extend(Reg(i), src, bits, signed) =>
      field(ins, i, false, src, next, bits, signed)
    _ => general
  }
}

///|
/// Direct encoding of register fields and zero/sign-extension. A dword
/// write clears the high half, while a byte or word merges into the slot.
fn field(
  ins : @x86.Instruction,
  dst : Int32,
  high : Bool,
  src : @x86.Operand,
  next : UInt64,
  bits : Int32,
  signed : Bool,
) -> (UInt64, UInt64, UInt64) {
  let n = ins.len
  let detail = (ins.bits / 8) | (if high { @tape.HIGH_LEFT } else { 0 })
  let sign = if signed { 1UL << (bits - 1) } else { 0UL }
  match src {
    Reg(i) | High(i) =>
      (
        @tape.encode(
          @tape.FIELD,
          n,
          a=dst,
          b=i,
          detail=detail | (if src is High(_) { @tape.HIGH_RIGHT } else { 0 }),
        ),
        @ir.mask(bits),
        sign,
      )
    Imm(x) =>
      (
        @tape.encode(@tape.FIELD, n, a=dst, detail=detail | @tape.IMMEDIATE),
        0UL,
        x,
      )
    Mem(addr) if prepared_address(addr) && ins.bits >= 32 && !signed =>
      (
        @tape.encode(@tape.LOAD, n, a=dst, mode=mode(addr), width=bits / 8),
        bias(addr, next),
        0UL,
      )
    Mem(addr) if prepared_address(addr) =>
      (
        @tape.encode(
          @tape.FIELD,
          n,
          a=dst,
          mode=mode(addr),
          width=bits / 8,
          detail=detail | @tape.MEMORY_RIGHT,
        ),
        bias(addr, next),
        sign,
      )
    _ => (@tape.encode(@tape.HANDLER, n), 0UL, 0UL)
  }
}
