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
  Predicate(3),
  Predicate(4),
  Predicate(5),
  Predicate(6),
  Predicate(7),
]

///|
pub fn[A : Eq] tag(table : FixedArray[A], value : A) -> Int32 {
  for i, item in table {
    if value == item {
      return i
    }
  }
  abort("unknown instruction selector")
}

///|
pub let alus : FixedArray[@x86.Alu] = [
  Add,
  Or,
  Adc,
  Sbb,
  And,
  Sub,
  Xor,
  Cmp,
  Test,
  Inc,
  Dec,
  Neg,
  Not,
]

///|
pub let scans : FixedArray[@x86.ScanKind] = [
  Forward,
  Reverse,
  Population,
  Leading,
  Trailing,
]

///|
pub let bits : FixedArray[@x86.BitKind] = [TestBit, SetBit, ResetBit, FlipBit]

///|
pub let strings : FixedArray[@x86.StringKind] = [Movs, Cmps, Stos, Lods, Scas]

///|
pub let segments : FixedArray[@x86.Segment] = [Flat, ES, CS, SS, DS, FS, GS]

///|
pub let events : FixedArray[@x86.Event] = [
  Breakpoint,
  Syscall,
  Interrupt3,
  Interrupt1,
  InterruptOverflow,
  ReadClock,
  ReadClockAux,
  ProcessorId,
  SegmentChange,
]
