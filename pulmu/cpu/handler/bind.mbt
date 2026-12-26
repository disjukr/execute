// SPDX-License-Identifier: MIT

///|
/// One immutable argument record per decoded instruction requiring
/// a generated handler. No block or frame address is part of a record.
/// The first word is filled by the engine after resolving the form.
pub const WORDS = 8

///|
/// One pair of physical addresses per access, up to eight for PUSHAD.
pub const MAX_CHECKS = 8

///|
pub const NEXT = 1

///|
pub const REGISTERS = 2

///|
pub const ADDRESS = 3

///|
pub const IMMEDIATE = 4

///|
/// The build selects register numbers 8, 9 and 10 for the three
/// explicit operands in a representative instruction. The emitter
/// binds them to the corresponding bytes of REGISTERS. All implicit
/// registers (including CL, AX, DX and the stack pointer) stay fixed.
pub const FIRST = 8

///|
pub const CONSTANT = 255

///|
fn segment_register(s : @x86.Segment) -> Int32 {
  match s {
    Flat => CONSTANT
    FS => @ir.FS_BASE
    GS => @ir.GS_BASE
    _ => @ir.DATA_BASES + tag(segments, s) - 1
  }
}

///|
/// Low four bytes hold base, index, scale plus address width, and
/// segment slot. The displacement remains a signed dword. Register
/// contents, segment bases and PC-relative addresses are evaluated
/// by the handler each time it runs.
fn address(
  out : FixedArray[UInt64],
  a : @x86.Address,
  lea~ : Bool = false,
) -> Unit {
  let seg = if lea { CONSTANT } else { segment_register(a.segment) }
  out[ADDRESS] = (a.base & 255).to_uint64() |
    ((a.index & 255).to_uint64() << 8) |
    ((a.address_bits | a.shift).to_uint64() << 16) |
    (seg.to_uint64() << 24) |
    (a.displacement.to_uint64() << 32)
}

///|
fn operand(out : FixedArray[UInt64], pos : Int32, v : @x86.Operand) -> Int32 {
  let (kind, slot) = match v {
    Reg(i) => (0, i)
    High(i) => (1, i)
    Mem(a) => {
      address(out, a)
      return 2
    }
    Xmm(i) => (3, @ir.XMM + 2 * i)
    Mm(i) => (4, @ir.ST + 2 * i)
    Imm(n) => {
      out[IMMEDIATE] = n
      (0, CONSTANT)
    }
  }
  out[REGISTERS] = out[REGISTERS] | (slot.to_uint64() << (pos * 8))
  kind
}

///|
fn same_byte_pair(a : @x86.Operand, b : @x86.Operand) -> Bool {
  match (a, b) {
    (High(i), Reg(j)) | (Reg(i), High(j)) => i == j
    _ => false
  }
}

///|
fn x87(out : FixedArray[UInt64], op : @x86.FpuOp, code : Int32) -> Int32 {
  out[IMMEDIATE] = code.to_uint64()
  match op {
    FxState(a, load) => {
      address(out, a)
      return 2048 + load.to_int()
    }
    Load(Real(a, _))
    | Store(Real(a, _), _, _)
    | Arithmetic(_, _, Real(a, _), _, _)
    | Compare(Real(a, _), _, _, _)
    | Environment(a, _, _)
    | Status(Mem(a)) => address(out, a)
    _ => return code
  }
  // Mod and r/m select an address, not an x87 operation. FOP still
  // receives the original eleven bits via the immediate field.
  code & 0x738
}

///|
priv struct Form {
  out : FixedArray[UInt64]
  width : Int32
  wide : Bool
}

///|
fn Form::key(
  self : Form,
  family : Int32,
  param : Int32,
  width~ : Int32 = -1,
  native~ : Bool = false,
) -> UInt64 {
  family.to_uint64() |
  ((if width < 0 { self.width } else { width }).to_uint64() << 8) |
  ((native && self.wide).to_uint64() << 17) |
  (param.to_uint64() << 32)
}

///|
fn Form::one(
  self : Form,
  f : Int32,
  a : @x86.Operand,
  p~ : Int32 = 0,
  native~ : Bool = false,
) -> UInt64 {
  self.key(f, p, native~) | (operand(self.out, 0, a).to_uint64() << 18)
}

///|
fn Form::two(
  self : Form,
  f : Int32,
  a : @x86.Operand,
  b : @x86.Operand,
  p~ : Int32 = 0,
) -> UInt64 {
  self.one(f, a, p~) | (operand(self.out, 1, b).to_uint64() << 21)
}

///|
fn Form::three(
  self : Form,
  f : Int32,
  a : @x86.Operand,
  b : @x86.Operand,
  c : @x86.Operand,
  p~ : Int32 = 0,
) -> UInt64 {
  self.two(f, a, b, p~) | (operand(self.out, 2, c).to_uint64() << 24)
}

///|
/// Key fields are disjoint. The same exhaustive matcher runs on the
/// prototype at build time and the decoded instruction at first use.
/// Width and execution mode participate only where they affect lifting.
pub fn bind(
  out : FixedArray[UInt64],
  ins : @x86.Instruction,
  pc : UInt64,
  wide : Bool,
) -> UInt64 {
  let mask = if wide { 0xffffffffffffffffUL } else { 0xffffffffUL }
  let next = (pc + ins.len.to_uint64()) & mask
  out[NEXT] = next
  out[REGISTERS] = 0UL
  let w = ins.bits
  let form : Form = { out, width: w, wide, }
  fn target(d : Int32) -> Unit {
    out[IMMEDIATE] = (next + d.to_int64().reinterpret_as_uint64()) & mask
  }
  match ins.op {
    Nop => form.key(0, 0, width=0)
    Ud2 => form.key(1, 0, width=0)
    Move(d, s) => form.two(2, d, s)
    MoveOffset(n, seg, store) => {
      out[IMMEDIATE] = n
      form.key(3, tag(segments, seg) * 2 + store.to_int())
    }
    Extend(d, s, from, signed) =>
      form.two(4, d, s, p=from * 2 + signed.to_int())
    Lea(d, a) => {
      address(out, a, lea=true)
      form.one(5, d)
    }
    Exchange(d, s) => form.two(6, d, s, p=same_byte_pair(d, s).to_int())
    ExchangeAdd(d, s) => form.two(7, d, s, p=same_byte_pair(d, s).to_int())
    CompareExchange(d, s) =>
      form.two(8, d, s, p=(d is (Reg(0) | High(0))).to_int())
    ComparePair(a) => {
      address(out, a)
      form.key(9, 0)
    }
    Fence => form.key(10, 0, width=0)
    Direction(v) => form.key(11, v.to_int(), width=0)
    StringOp(k, ab, seg, rep) => {
      let mode = if rep == 0 {
        0
      } else if rep == 0xf3 && k is (Scas | Cmps) {
        2
      } else {
        1
      }
      let segment = if k is (Scas | Stos) { 0 } else { tag(segments, seg) }
      form.key(
        12,
        tag(strings, k) | (ab << 3) | (segment << 10) | (mode << 13),
        native=true,
      )
    }
    X87(op, code) => {
      let width = match op {
        Environment(_, _, _) => if w == 16 { 16 } else { 32 }
        FxState(_, _) => if w == 64 { 64 } else { 32 }
        _ => 0
      }
      form.key(13, x87(out, op, code), width~, native=op is FxState(_, _))
    }
    WaitFpu => form.key(14, 0, width=0)
    ReadXcr => form.key(15, 0, width=0)
    Mmx(d, s, op) =>
      form.two(16, d, s, p=if op is Some(k) { tag(packed, k) + 1 } else { 0 })
    Emms => form.key(17, 0, width=0)
    FloatControl(d, load, simd) =>
      form.one(18, d, p=load.to_int() * 2 + simd.to_int())
    System(event) => form.key(19, event.code(), width=0)
    Binary(k, d, s) => form.two(20, d, s, p=tag(alus, k))
    Unary(k, d) => form.one(21, d, p=tag(alus, k))
    Divide(s, signed) => form.one(22, s, p=signed.to_int())
    ExtendPair => form.key(23, 0)
    Multiply(s, signed) => form.one(24, s, p=signed.to_int())
    SignedProduct(d, a, b) => form.three(25, d, a, b)
    Shift(k, d, n, None) => form.two(26, d, n, p=tag(shifts, k))
    Shift(k, d, n, Some(s)) => form.three(27, d, n, s, p=tag(shifts, k))
    BitTest(k, d, i) =>
      form.two(28, d, i, p=2 * tag(bits, k) + (i is Imm(_)).to_int())
    Scan(k, d, s) => form.two(29, d, s, p=tag(scans, k))
    ByteSwap(d) => form.one(30, d)
    MoveSwap(d, s) => form.two(85, d, s)
    AdjustPrivilege(d, s) => form.two(86, d, s)
    SetIf(cc, d) => form.one(31, d, p=cc)
    MoveIf(cc, d, s) => form.two(32, d, s, p=cc)
    Jump(d) => {
      target(d)
      form.key(33, 0, width=0)
    }
    JumpIf(cc, d) => {
      target(d)
      form.key(34, cc, width=0)
    }
    CountBranch(kind, d) => {
      target(d)
      form.key(81, kind)
    }
    Call(d) => {
      target(d)
      form.key(35, 0, native=true)
    }
    Xlat(a) => {
      address(out, a)
      form.key(79, 0)
    }
    FarJump(a) => {
      address(out, a)
      form.key(36, 0)
    }
    FarImmediate(v, seg) => {
      out[IMMEDIATE] = v
      out[IMMEDIATE + 1] = seg.to_uint64()
      form.key(37, 0, width=0)
    }
    FarReturn(n, iret) => {
      out[IMMEDIATE] = n.to_uint64()
      form.key(38, iret.to_int(), native=true)
    }
    SegmentMove(seg, d, load) => form.one(39, d, p=seg * 2 + load.to_int())
    SegmentStack(seg, pop) => form.key(40, seg * 2 + pop.to_int(), native=true)
    FlagMove(load, stack) =>
      form.key(41, load.to_int() * 2 + stack.to_int(), native=true)
    CarryFlag(value) => form.key(42, value + 1, width=0)
    Leave => form.key(43, 0, native=true)
    StackAll(pop) => form.key(80, pop.to_int())
    DecimalAdjust(ascii, subtract) =>
      form.key(82, 2 * ascii.to_int() + subtract.to_int())
    AdjustRadix(divide, base) => {
      out[IMMEDIATE] = base
      form.key(83, divide.to_int())
    }
    Salc => form.key(84, 0)
    Indirect(s, call) => form.one(44, s, p=call.to_int(), native=true)
    Ret(n) => {
      out[IMMEDIATE] = n.to_uint64()
      form.key(45, 0, native=true)
    }
    Push(s) => form.one(46, s, native=true)
    Pop(d) =>
      form.one(
        47,
        d,
        p=match d {
          Reg(@ir.SP) => 1
          Mem(a) if a.base == @ir.SP => 2
          _ => 0
        },
        native=true,
      )
    VectorMove(d, s, aligned) => form.two(48, d, s, p=aligned.to_int())
    Dot(i, s, k) =>
      form.two(49, Xmm(i), s, p=if w == 32 { k } else { k & 0x33 })
    HorizontalFloat(i, s, k) => form.two(50, Xmm(i), s, p=k)
    RoundFloat(i, s, k, scalar) =>
      form.two(51, Xmm(i), s, p=k * 2 + scalar.to_int())
    FloatMath(k, i, s, scalar) =>
      form.two(52, Xmm(i), s, p=tag(floats, k) * 2 + scalar.to_int())
    CompareFloat(i, s, quiet) => form.two(53, Xmm(i), s, p=quiet.to_int())
    Convert(d, s, from, to, count, trunc) =>
      form.two(
        54,
        d,
        s,
        p=from | (to << 8) | (count << 16) | (trunc.to_int() << 24),
      )
    ScalarMove(d, s, clear) => form.two(55, d, s, p=clear.to_int())
    MoveHalf(d, s, high) => form.two(56, d, s, p=high.to_int())
    DupLow(i, s) => form.two(57, Xmm(i), s)
    ExtractLane(d, s, k) => form.two(58, d, s, p=k & (128 / w - 1))
    InsertLane(d, s, k) => form.two(59, d, s, p=k & (128 / w - 1))
    Crc32(d, s) => form.two(60, d, s)
    CompareText(i, s, code) => {
      out[IMMEDIATE] = code.to_uint64()
      form.two(61, Xmm(i), s, p=code & 0x1c1)
    }
    Blend(i, s) => form.two(62, Xmm(i), s)
    Widen(i, s, from, signed) =>
      form.two(63, Xmm(i), s, p=from * 2 + signed.to_int())
    TestVector(i, s) => form.two(64, Xmm(i), s)
    MinPosition(i, s) => form.two(65, Xmm(i), s)
    InsertFloat(i, s, k) =>
      form.two(66, Xmm(i), s, p=if s is Mem(_) { k & 63 } else { k })
    AlignRight(i, s, k) => form.two(67, Xmm(i), s, p=k.min(32))
    Swizzle(d, s) => form.two(68, d, s)
    Supplemental(k, d, s) => form.two(69, d, s, p=k)
    MultipleSad(i, s, k) => form.two(70, Xmm(i), s, p=k)
    AlignMmx(d, s, k) => form.two(71, d, s, p=k.min(16))
    PackedOp(k, i, s) => form.two(72, Xmm(i), s, p=tag(packed, k))
    Narrow(i, s, signed) => form.two(73, Xmm(i), s, p=signed.to_int())
    MoveMask(i, j) => form.two(74, Reg(i), Xmm(j))
    Shuffle(i, s, lo, hi) => {
      let key = form.two(75, Xmm(i), s)
      out[IMMEDIATE] = lo
      out[IMMEDIATE + 1] = hi
      key
    }
    PackedShift(k, i, s) => form.two(76, Xmm(i), s, p=tag(shifts, k))
    Vex(op, d, l, s, both) => {
      let variant = match op {
        Copy(aligned) => aligned.to_int()
        Integer(k) => 2 + tag(packed, k)
        Arithmetic(k) => 32 + tag(floats, k)
        Rearrange(a, b, c, d) => {
          out[IMMEDIATE] = a
          out[IMMEDIATE + 1] = b
          out[IMMEDIATE + 2] = c
          out[IMMEDIATE + 3] = d
          61
        }
        SwizzleBytes => 62
      }
      form.three(77, d, Xmm(l), s, p=variant * 2 + both.to_int())
    }
    Vzero(all) => form.key(78, all.to_int(), width=0, native=true)
  }
}
