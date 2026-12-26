// SPDX-License-Identifier: MIT

///|
/// Mode selects the instruction and address defaults. Register numbers
/// follow the encoding. Base 16 denotes the address *after* the instruction.
/// A negative base or index means that component is absent.
#derive(Eq, @debug.Debug)
pub(all) struct Address {
  base : Int32
  index : Int32
  shift : Int32
  displacement : Int32
  address_bits : Int32
  segment : Segment
}

///|
#derive(Eq, @debug.Debug)
pub(all) enum Segment {
  Flat
  ES
  CS
  SS
  DS
  FS
  GS
}

///|
#derive(Eq, @debug.Debug)
pub(all) enum Operand {
  Reg(Int32)
  High(Int32)
  Mem(Address)
  Imm(UInt64)
  Xmm(Int32)
  Mm(Int32)
}

///|
#derive(Eq, @debug.Debug)
pub(all) enum Alu {
  Add
  Or
  Adc
  Sbb
  And
  Sub
  Xor
  Cmp
  Test
  Inc
  Dec
  Neg
  Not
}

///|
#derive(Eq, Hash, @debug.Debug)
pub(all) enum Packed {
  And
  AndNot
  Or
  Xor
  Add
  Sub
  Mul
  MulHighS
  MulHighU
  MultiplyAdd
  MulEvenS
  MulEvenU
  Equal
  Greater
  MinU
  MaxU
  MinS
  MaxS
  Average
  AddSatU
  AddSatS
  SubSatU
  SubSatS
}

///|
/// Conditional branches and moves use the 4-bit x86 condition number.
#derive(Eq, @debug.Debug)
pub(all) enum Op {
  Nop
  Ud2
  Move(Operand, Operand)
  Xlat(Address)
  DecimalAdjust(Bool, Bool)
  AdjustRadix(Bool, UInt64)
  Salc
  MoveOffset(UInt64, Segment, Bool)
  Extend(Operand, Operand, Int32, Bool)
  Lea(Operand, Address)
  Exchange(Operand, Operand)
  ExchangeAdd(Operand, Operand)
  CompareExchange(Operand, Operand)
  ComparePair(Address)
  Fence
  Direction(Bool)
  StringOp(StringKind, Int32, Segment, Int32)
  X87(FpuOp, Int32)
  WaitFpu
  ReadXcr
  Mmx(Operand, Operand, Packed?)
  Emms
  FloatControl(Operand, Bool, Bool)
  System(Event)
  Binary(Alu, Operand, Operand)
  Unary(Alu, Operand)
  Divide(Operand, Bool)
  ExtendPair
  Multiply(Operand, Bool)
  SignedProduct(Operand, Operand, Operand)
  Shift(ShiftKind, Operand, Operand, Operand?)
  BitTest(BitKind, Operand, Operand)
  Scan(ScanKind, Operand, Operand)
  ByteSwap(Operand)
  MoveSwap(Operand, Operand)
  AdjustPrivilege(Operand, Operand)
  SetIf(Int32, Operand)
  MoveIf(Int32, Operand, Operand)
  Jump(Int32)
  JumpIf(Int32, Int32)
  // Low two opcode bits, signed rel8. Width selects CX, ECX or RCX.
  CountBranch(Int32, Int32)
  Call(Int32)
  FarJump(Address)
  FarImmediate(UInt64, Int32)
  FarReturn(Int32, Bool)
  SegmentMove(Int32, Operand, Bool)
  SegmentStack(Int32, Bool)
  FlagMove(Bool, Bool)
  CarryFlag(Int32)
  Leave
  StackAll(Bool)
  Indirect(Operand, Bool)
  Ret(Int32)
  Push(Operand)
  Pop(Operand)
  VectorMove(Operand, Operand, Bool)
  Dot(Int32, Operand, Int32)
  HorizontalFloat(Int32, Operand, Int32)
  RoundFloat(Int32, Operand, Int32, Bool)
  FloatMath(FloatOp, Int32, Operand, Bool)
  CompareFloat(Int32, Operand, Bool)
  Convert(Operand, Operand, Int32, Int32, Int32, Bool)
  ScalarMove(Operand, Operand, Bool)
  MoveHalf(Operand, Operand, Bool)
  DupLow(Int32, Operand)
  ExtractLane(Operand, Operand, Int32)
  InsertLane(Operand, Operand, Int32)
  Crc32(Operand, Operand)
  CompareText(Int32, Operand, Int32)
  Blend(Int32, Operand)
  Widen(Int32, Operand, Int32, Bool)
  TestVector(Int32, Operand)
  MinPosition(Int32, Operand)
  InsertFloat(Int32, Operand, Int32)
  AlignRight(Int32, Operand, Int32)
  Swizzle(Operand, Operand)
  Supplemental(Int32, Operand, Operand)
  MultipleSad(Int32, Operand, Int32)
  AlignMmx(Operand, Operand, Int32)
  PackedOp(Packed, Int32, Operand)
  Narrow(Operand, Operand, Bool)
  MoveMask(Int32, Operand)
  Shuffle(Operand, Operand, UInt64, UInt64)
  PackedShift(ShiftKind, Operand, Operand)
  Vex(VexOp, Operand, Int32, Operand, Bool)
  Vzero(Bool)
}

///|
/// The VEX forms carry a separate first source and specify whether to
/// operate on both 128-bit halves or clear the upper half after a write.
#derive(Eq, @debug.Debug)
pub(all) enum VexOp {
  Copy(Bool)
  Integer(Packed)
  Arithmetic(FloatOp)
  Rearrange(UInt64, UInt64, UInt64, UInt64)
  SwizzleBytes
}

///|
#derive(Eq, @debug.Debug)
pub(all) struct Instruction {
  op : Op
  bits : Int32
  len : Int32
  locked : Bool
}

///|
/// Unsupported must side-exit. It cannot be mapped to a guest #UD.
#derive(Eq, @debug.Debug)
pub(all) suberror DecodeError {
  Truncated
  TooLong
  Unsupported
  Invalid
}

///|
#derive(Eq, @debug.Debug)
pub(all) enum Event {
  Breakpoint
  Syscall
  Interrupt3
  Interrupt1
  InterruptOverflow
  ReadClock
  ReadClockAux
  ProcessorId
  SegmentChange
}

///|
pub fn Event::code(self : Event) -> Int32 {
  match self {
    Breakpoint => 11
    Syscall => 12
    Interrupt3 => 13
    Interrupt1 => 28
    InterruptOverflow => 29
    ReadClock => 14
    ReadClockAux => 15
    ProcessorId => 16
    SegmentChange => 20
  }
}

///|
#derive(Eq, Hash, @debug.Debug)
pub(all) enum ShiftKind {
  Left
  Right
  Arithmetic
  RotateLeft
  RotateRight
  ThroughLeft
  ThroughRight
  DoubleLeft
  DoubleRight
}

///|
#derive(Eq, @debug.Debug)
pub(all) enum BitKind {
  TestBit
  SetBit
  ResetBit
  FlipBit
}

///|
#derive(Eq, Hash, @debug.Debug)
pub(all) enum ScanKind {
  Forward
  Reverse
  Population
  Leading
  Trailing
}

///|
#derive(Eq, @debug.Debug)
pub(all) enum StringKind {
  Movs
  Cmps
  Stos
  Lods
  Scas
}

///|
#derive(Eq, Hash, @debug.Debug)
pub(all) enum FloatOp {
  FAdd
  FSub
  FMul
  FDiv
  FSqrt
  FRcp
  FRsqrt
  FMin
  FMax
  Predicate(Int32)
}
