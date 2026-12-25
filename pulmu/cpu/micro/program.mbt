// SPDX-License-Identifier: MIT

///|
pub let packed : FixedArray[@x86.Packed] = [
  And,
  AndNot,
  Or,
  Xor,
  Add,
  Sub,
  Mul,
  MulHighS,
  MulHighU,
  MultiplyAdd,
  MulEvenS,
  MulEvenU,
  Equal,
  Greater,
  MinU,
  MaxU,
  MinS,
  MaxS,
  Average,
  AddSatU,
  AddSatS,
  SubSatU,
  SubSatS,
]

///|
pub let shifts : FixedArray[@x86.ShiftKind] = [
  Left,
  Right,
  Arithmetic,
  RotateLeft,
  RotateRight,
  ThroughLeft,
  ThroughRight,
  DoubleLeft,
  DoubleRight,
]

///|
pub let floats : FixedArray[@x86.FloatOp] = [
  FAdd,
  FSub,
  FMul,
  FDiv,
  FSqrt,
  FRcp,
  FRsqrt,
  FMin,
  FMax,
  Predicate(0),
  Predicate(1),
  Predicate(2),
]

///|
fn[A : Eq] tag(table : FixedArray[A], value : A) -> Int32 {
  for i, item in table {
    if value == item {
      return i
    }
  }
  abort("unlowered micro operation")
}

///|
fn binary(op : @ir.Binary) -> Int32 {
  match op {
    Add => ADD
    Mul => MUL
    Sub => SUB
    And => AND
    Or => OR
    Xor => XOR
    Shl => SHL
    Shr => SHR
    Sar => SAR
    Eq => EQ
    Lt => LT
  }
}

///|
/// Six 16-bit operands, an 8-bit opcode, an 8-bit width, a 16-bit
/// selector and one unmodified literal. Check and Load keep the width
/// separate from the address. No object pointers survive preparation.
fn record(
  output : FixedArray[UInt64],
  index : Int32,
  op : Int32,
  a~ : Int32 = 0,
  b~ : Int32 = 0,
  c~ : Int32 = 0,
  d~ : Int32 = 0,
  e~ : Int32 = 0,
  f~ : Int32 = 0,
  width~ : Int32 = 0,
  kind~ : Int32 = 0,
  literal~ : UInt64 = 0UL,
) -> Unit {
  let start = 1 + index * WORDS
  output[start] = op.to_uint64() |
    (width.to_uint64() << 8) |
    (a.to_uint64() << 16) |
    (b.to_uint64() << 32) |
    (c.to_uint64() << 48)
  output[start + 1] = d.to_uint64() |
    (e.to_uint64() << 16) |
    (f.to_uint64() << 32) |
    (kind.to_uint64() << 48)
  output[start + 2] = literal
}

///|
fn node(out : FixedArray[UInt64], i : Int32, n : @ir.Node) -> Unit {
  match n {
    Parameter(_) => abort("unbound instruction operand")
    Literal(value) | CodeAddress(value) =>
      record(out, i, LITERAL, literal=value)
    Bin(op, a, b) => record(out, i, binary(op), a~, b~)
    Select(a, b, c) => record(out, i, SELECT, a~, b~, c~)
    Bit(a, pos) => record(out, i, BIT, a~, width=pos)
    EvenParity(a) => record(out, i, PARITY, a~)
    Auxiliary(a, b, c) => record(out, i, AUX, a~, b~, c~)
    Overflow(a, b, c, sign, sub) =>
      record(
        out,
        i,
        OVERFLOW,
        a~,
        b~,
        c~,
        width=sign,
        literal=if sub { 0UL } else { 0xffffffffffffffffUL },
      )
    Count(scan, a) => {
      let op = match scan {
        Leading | Reverse => CLZ
        Trailing | Forward => CTZ
        Population => POPCNT
      }
      record(out, i, op, a~)
    }
    SignExtend(a, w) => record(out, i, SIGN_EXTEND, a~, width=64 - w)
    Quotient(a, b, c) => record(out, i, QUOTIENT, a~, b~, c~)
    Carry(a, b, mask, c) => record(out, i, CARRY, a~, b~, c~, literal=mask)
    Borrow(a, b, c) => record(out, i, BORROW, a~, b~, c~)
    ByteSwap(a, w) => record(out, i, BSWAP, a~, width=w)
    Assist(kind, a, b, c, d, e, f) =>
      record(out, i, ASSIST, a~, b~, c~, d~, e~, f~, kind~)
    FloatEval(kind, a, b, c, d, e) =>
      record(out, i, FLOAT, a~, b~, c~, d~, e~, literal=kind.to_uint64())
    FloatMeta(_) => record(out, i, META)
    Float4(kind, a, b, c, d, e) =>
      record(out, i, FLOAT4, a~, b~, c~, d~, e~, kind~)
    Float4Half(_, high) => record(out, i, if high { HIGH } else { LOW })
    FloatBinary(op, w, a, b) =>
      record(out, i, BINARY_FLOAT, a~, b~, width=w, kind=tag(floats, op))
    Int32ToDouble(a, high) => record(out, i, DOUBLE, a~, kind=high.to_int())
    Swizzle(a, b, c) => record(out, i, SWIZZLE, a~, b~, c~)
    Shuffle(a, b, c, d, m) => record(out, i, SHUFFLE, a~, b~, c~, d~, literal=m)
    Narrow(w, signed, a, b) =>
      record(out, i, NARROW, a~, b~, width=w, kind=signed.to_int())
    MoveMask(w, a, b) => record(out, i, MOVE_MASK, a~, b~, width=w)
    PackedShift(op, w, a, b) =>
      record(out, i, PACKED_SHIFT, a~, b~, width=w, kind=tag(shifts, op))
    Lanes(op, w, a, b) =>
      record(out, i, LANES, a~, b~, width=w, kind=tag(packed, op))
    SkipIfZero(a, next) => record(out, i, SKIP, a~, literal=next)
    TrapIf(a, reason) => record(out, i, TRAP, a~, kind=reason)
    Check(a, bytes, aligned, write) =>
      record(
        out,
        i,
        CHECK,
        a~,
        b=bytes,
        kind=write.to_int() | (aligned.to_int() << 1),
      )
    Load(a, offset, bytes) => record(out, i, LOAD, a~, b=offset, width=bytes)
  }
}

///|
/// Evaluate every faultable node before committing stores and registers.
/// A direct input of a parallel assignment must be captured before a
/// prior assignment can overwrite it (XCHG, indirect CALL, vector swaps).
pub fn prepare(step : @ir.Step) -> FixedArray[UInt64] {
  let mut n = step.nodes.length()
  let mut captured = 0
  for (_, value) in step.writes {
    if value < @ir.SLOTS {
      captured += 1
    }
  }
  let total = n + captured + step.stores.length() + step.writes.length() + 1
  guard total <= 65536 - @ir.SLOTS else { abort("oversized instruction") }
  let out = FixedArray::make(1 + total * WORDS, 0UL)
  out[0] = step.barrier.to_uint64() |
    ((step.barrier && step.stores.is_empty()).to_uint64() << 1)
  for i, item in step.nodes {
    node(out, i, item)
  }
  let mut input = @ir.SLOTS + n
  for (_, value) in step.writes {
    if value < @ir.SLOTS {
      record(out, n, COPY, a=value)
      n += 1
    }
  }
  for store in step.stores {
    record(
      out,
      n,
      STORE,
      a=store.address,
      b=store.offset,
      c=store.value,
      width=store.bytes,
    )
    n += 1
  }
  for (slot, src) in step.writes {
    let value = if src < @ir.SLOTS {
      input += 1
      input - 1
    } else {
      src
    }
    record(out, n, COMMIT, a=value, b=slot)
    n += 1
  }
  let event = match step.event {
    Some(e) => e.code()
    None => 0
  }
  record(out, n, END, kind=event)
  out
}
