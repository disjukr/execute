// SPDX-License-Identifier: MIT

///|
fn flat(a : @x86.Address) -> Bool {
  a.address_bits == 64 && a.segment is Flat
}

///|
/// Fold RIP into the constant before recording the address. A simple
/// base register keeps its native slot number (0..15). Bit 4 marks a
/// missing base, bit 5 a scaled index, then four index and two scale bits.
fn mode(a : @x86.Address) -> Int32 {
  let base = if a.base < 0 { 16 } else { a.base }
  if a.index < 0 {
    base
  } else {
    base | 32 | (a.index << 6) | (a.shift << 10)
  }
}

///|
fn bias(a : @x86.Address, next : UInt64) -> UInt64 {
  let d = a.displacement.to_int64().reinterpret_as_uint64()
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
) -> (UInt64, UInt64, UInt64) {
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
    Mem(addr) if flat(addr) && (operation & @tape.FLAGS_ONLY) != 0 => {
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
    Mem(addr) if flat(addr) => {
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
    Mem(addr) if flat(addr) =>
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
) -> (UInt64, UInt64, UInt64) {
  let n = ins.len
  let general = (@tape.encode(@tape.HANDLER, n), 0UL, 0UL)
  if ins.locked {
    return general
  }
  match ins.op {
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
    SignedProduct(Reg(dst), Reg(lhs), Mem(addr)) if flat(addr) =>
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
    SignedProduct(Reg(dst), Mem(addr), Imm(x)) if flat(addr) =>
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
    MoveIf(cc, Reg(i), Mem(a)) if flat(a) =>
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
        Mem(addr) if flat(addr) =>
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
      encode_integer(ins, next, @tape.ALU, detail, lhs, rhs)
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
      encode_integer(ins, next, @tape.ALU, detail, dst, Imm(x))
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
    Indirect(Reg(i), true) if ins.bits == 32 =>
      (@tape.encode(@tape.PUSH_IP32, n, a=i), 0UL, 0UL)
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
    Indirect(Mem(a), call) if ins.bits == 64 && flat(a) =>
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
    Lea(Reg(i), addr) if ins.bits >= 32 && flat(addr) =>
      (
        @tape.encode(@tape.ADDR, n, a=i, mode=mode(addr)),
        bias(addr, next),
        @ir.mask(ins.bits),
      )
    VectorMove(Xmm(i), Xmm(j), _) =>
      (
        @tape.encode(@tape.WIDE_COPY, n, a=@ir.XMM + 2 * i, b=@ir.XMM + 2 * j),
        0UL,
        0UL,
      )
    VectorMove(Xmm(i), Mem(addr), aligned)
    | VectorMove(Mem(addr), Xmm(i), aligned) if flat(addr) => {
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
    Move(Xmm(i), Mem(addr)) | ScalarMove(Xmm(i), Mem(addr), _) if flat(addr) =>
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
    Move(Mem(addr), Xmm(i)) | ScalarMove(Mem(addr), Xmm(i), _) if flat(addr) =>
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
    Move(Mem(addr), Reg(i) | High(i) as src) if flat(addr) =>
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
    Move(Mem(addr), Imm(x)) if flat(addr) =>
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
    Mem(addr) if flat(addr) && ins.bits >= 32 && !signed =>
      (
        @tape.encode(@tape.LOAD, n, a=dst, mode=mode(addr), width=bits / 8),
        bias(addr, next),
        0UL,
      )
    Mem(addr) if flat(addr) =>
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
