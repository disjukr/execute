// SPDX-License-Identifier: MIT

///|
#derive(Eq, @debug.Debug)
pub(all) enum FloatArg {
  Stack(Int32)
  Real(Address, Int32)
  Constant(Int32)
}

///|
#derive(Eq, @debug.Debug)
pub(all) enum FpuOp {
  Load(FloatArg)
  Store(FloatArg, Bool, Bool)
  Arithmetic(Int32, Int32, FloatArg, Bool, Bool)
  Compare(FloatArg, Int32, Bool, Bool)
  Exchange(Int32)
  MoveIf(Int32, Int32)
  StorePopUnchecked(Int32)
  FreePop(Int32)
  Sign(Bool)
  Examine
  Extract
  Trig(Int32, Bool)
  Status(Operand)
  Initialize
  Clear
  Environment(Address, Bool, Bool)
  FxState(Address, Bool)
  Free(Int32)
  Advance(Int32)
}

///|
fn arithmetic(
  group : Int32,
  arg : FloatArg,
  dst : Int32,
  reverse : Bool,
  pop : Bool,
) -> FpuOp {
  match group {
    2 | 3 => Compare(arg, group - 2, false, false)
    _ => {
      let op = match group {
        0 => @fp.ADD
        1 => @fp.MUL
        4 | 5 => @fp.SUB
        _ => @fp.DIV
      }
      Arithmetic(op, dst, arg, group >= 4 && ((group & 1) != 0) != reverse, pop)
    }
  }
}

///|
fn[S : Encoding] Reader::x87(
  self : Reader[S],
  b : Int32,
  width : Int32,
) -> Instruction raise DecodeError {
  let m = self.byte()
  let g = group(m)
  let i = m & 7
  let opcode = ((b & 7) << 8) | m
  if m < 0xc0 {
    guard self.rm(m, 32) is Mem(addr) else { raise Invalid }
    if b == 0xd9 && (g == 5 || g == 7) {
      return self.done(FloatControl(Mem(addr), g == 5, false), 16)
    }
    let op = match (b, g) {
      (0xd9, 0) => Load(Real(addr, @fp.F32))
      (0xd9, 2 | 3) => Store(Real(addr, @fp.F32), g == 3, false)
      (0xd9, 4 | 6) => Environment(addr, g == 4, false)
      (0xdd, 0) => Load(Real(addr, @fp.F64))
      (0xdd, 1) => Store(Real(addr, @fp.I64), true, true)
      (0xdd, 2 | 3) => Store(Real(addr, @fp.F64), g == 3, false)
      (0xdd, 4 | 6) => Environment(addr, g == 4, true)
      (0xdd, 7) => Status(Mem(addr))
      (0xdb | 0xdf, 0) =>
        Load(Real(addr, if b == 0xdb { @fp.I32 } else { @fp.I16 }))
      (0xdb | 0xdf, 1 | 2 | 3) =>
        Store(
          Real(addr, if b == 0xdb { @fp.I32 } else { @fp.I16 }),
          g != 2,
          g == 1,
        )
      (0xdf, 4) => Load(Real(addr, @fp.BCD))
      (0xdf, 6) => Store(Real(addr, @fp.BCD), true, false)
      (0xdb | 0xdf, 5) =>
        Load(Real(addr, if b == 0xdb { @fp.EXT } else { @fp.I64 }))
      (0xdb | 0xdf, 7) =>
        Store(
          Real(addr, if b == 0xdb { @fp.EXT } else { @fp.I64 }),
          true,
          false,
        )
      (0xd8 | 0xda | 0xdc | 0xde, _) => {
        let fmt = match b {
          0xd8 => @fp.F32
          0xda => @fp.I32
          0xdc => @fp.F64
          _ => @fp.I16
        }
        arithmetic(g, Real(addr, fmt), 0, false, false)
      }
      _ => raise Unsupported
    }
    return self.done(X87(op, opcode), width)
  }
  let op = match (b, m) {
    (0xd8, _) => arithmetic(g, Stack(i), 0, false, false)
    (0xd9, 0xc0..<=0xc7) => Load(Stack(i))
    (0xd9 | 0xdd | 0xdf, 0xc8..<=0xcf) => Exchange(i)
    (0xd9, 0xd8..<=0xdf) => StorePopUnchecked(i)
    (0xd9, 0xd0) | (0xdb, 0xe0 | 0xe1 | 0xe4) => return self.done(Nop, width)
    (0xd9, 0xe0 | 0xe1) => Sign(m == 0xe1)
    (0xd9, 0xe4) => Compare(Constant(6), 0, false, false)
    (0xd9, 0xe5) => Examine
    (0xd9, 0xe8..<=0xee) => Load(Constant(i))
    (0xd9, 0xf0) => Arithmetic(@fp.EXP2M1, 0, Stack(0), false, false)
    (0xd9, 0xf1) => Arithmetic(@fp.LOG, 1, Stack(0), false, true)
    (0xd9, 0xf2) => Trig(@fp.TAN, true)
    (0xd9, 0xf3) => Arithmetic(@fp.ATAN, 1, Stack(0), false, true)
    (0xd9, 0xf4) => Extract
    (0xd9, 0xf5) => Arithmetic(@fp.REM_NEAREST, 0, Stack(1), false, false)
    (0xd9, 0xf6 | 0xf7) => Advance(if m == 0xf6 { -1 } else { 1 })
    (0xd9, 0xf8) => Arithmetic(@fp.REM, 0, Stack(1), false, false)
    (0xd9, 0xfa) => Arithmetic(@fp.SQRT, 0, Stack(0), false, false)
    (0xd9, 0xf9) => Arithmetic(@fp.LOG1P, 1, Stack(0), false, true)
    (0xd9, 0xfb) => Trig(@fp.SIN, true)
    (0xd9, 0xfc) => Arithmetic(@fp.ROUND, 0, Stack(0), false, false)
    (0xd9, 0xfd) => Arithmetic(@fp.SCALE, 0, Stack(1), false, false)
    (0xd9, 0xfe) => Trig(@fp.SIN, false)
    (0xd9, 0xff) => Trig(@fp.COS, false)
    (0xda | 0xdb, 0xc0..<=0xdf) => {
      let cc = if g == 3 { 10 } else { (g + 1) * 2 }
      MoveIf(i, cc + (b & 1))
    }
    (0xda, 0xe9) => Compare(Stack(1), 2, true, false)
    (0xdb, 0xe2) => Clear
    (0xdb, 0xe3) => Initialize
    (0xdb | 0xdf, 0xe8..<=0xf7) =>
      Compare(Stack(i), if b == 0xdf { 1 } else { 0 }, m < 0xf0, true)
    (0xdc, 0xd0..<=0xdf) => Compare(Stack(i), g - 2, false, false)
    (0xde, 0xd0..<=0xd7) => Compare(Stack(i), 1, false, false)
    (0xde, 0xd9) => Compare(Stack(1), 2, false, false)
    (0xdc | 0xde, _) if g != 2 && g != 3 =>
      arithmetic(g, Stack(0), i, true, b == 0xde)
    (0xdd, 0xc0..<=0xc7) => Free(i)
    (0xdd, 0xd0..<=0xdf) => Store(Stack(i), g == 3, false)
    (0xdd, 0xe0..<=0xef) => Compare(Stack(i), g - 4, true, false)
    (0xdf, 0xc0..<=0xc7) => FreePop(i)
    (0xdf, 0xd0..<=0xdf) => Store(Stack(i), true, false)
    (0xdf, 0xe0) => Status(Reg(0))
    _ => raise Unsupported
  }
  self.done(X87(op, opcode), width)
}
