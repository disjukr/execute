// SPDX-License-Identifier: MIT

///|
fn group(m : Int32) -> Int32 {
  (m >> 3) & 7
}

///|
fn alu(group : Int32) -> Alu {
  match group {
    0 => Add
    1 => Or
    2 => Adc
    3 => Sbb
    4 => And
    5 => Sub
    6 => Xor
    _ => Cmp
  }
}

///|
fn[S : Encoding] Reader::done(
  self : Reader[S],
  op : Op,
  bits : Int32,
) -> Instruction raise DecodeError {
  if self.locked {
    match op {
      Binary(kind, Mem(_), _) if !(kind is (Cmp | Test)) => ()
      BitTest(kind, Mem(_), _) if kind != TestBit => ()
      Unary(_, Mem(_))
      | Exchange(Mem(_), _)
      | ExchangeAdd(Mem(_), _)
      | ComparePair(_)
      | CompareExchange(Mem(_), _) => ()
      _ => raise Invalid
    }
  }
  let locked = self.locked || op is Exchange(Mem(_), _)
  { op, bits, len: self.source.consumed(), locked, }
}

///|
fn[S : Encoding] Reader::extended(
  self : Reader[S],
  width : Int32,
) -> Instruction raise DecodeError {
  let b = self.byte()
  if b == 0x0d || (b >= 0x18 && b <= 0x1f) {
    // Consume the complete addressing form without touching the
    // operand. This includes PREFETCH, reserved NOPs and ENDBR
    // on a CPU with MPX and CET disabled.
    ignore(self.rm(self.byte(), width))
    return self.done(Nop, width)
  }
  if !self.op16 && self.rep == 0 {
    if b == 0x77 {
      return self.done(Emms, 64)
    }
    if b is (0x6f | 0x7f | 0x6e | 0x7e) ||
      (b >= 0x60 && packed_kind(b) is Some(_)) {
      return self.mmx(b, width)
    }
  }
  if b is (0x2a | 0x2c | 0x2d | 0x5a | 0x5b | 0xe6) {
    return self.convert(b, width)
  }
  if b is (0x7c | 0x7d | 0xd0) &&
    ((self.op16 && self.rep == 0) || (!self.op16 && self.rep == 0xf2)) {
    let (dst, src) = self.xmm_pair()
    return self.done(
      HorizontalFloat(dst, src, b),
      if self.op16 {
        64
      } else {
        32
      },
    )
  }
  if b is (0x12 | 0x13 | 0x16 | 0x17) {
    return self.half_move(b)
  }
  if b == 0x6f ||
    b == 0x7f ||
    b == 0x10 ||
    b == 0x11 ||
    b == 0x28 ||
    b == 0x29 ||
    (b == 0x7e && self.rep == 0xf3) ||
    (b == 0xd6 && self.op16) {
    return self.vector_move(b)
  }
  if b == 0x70 ||
    (
      self.rep == 0 &&
      (
        b
        is (0x14
        | 0x15
        | 0xc6
        | 0x50
        | 0x60
        | 0x61
        | 0x62
        | 0x68
        | 0x69
        | 0x6a
        | 0x71
        | 0x72
        | 0x73
        | 0xd1
        | 0xd2
        | 0xd3
        | 0xd7
        | 0xe1
        | 0xe2
        | 0xf1
        | 0xf2
        | 0xf3) ||
        (self.op16 && b is (0x6c | 0x6d))
      )
    ) {
    return self.rearrange(b)
  }
  if b is (0x52 | 0x53) && !self.op16 && self.rep is (0 | 0xf3) {
    let (dst, src) = self.xmm_pair()
    let op = if b == 0x52 { FRsqrt } else { FRcp }
    return self.done(FloatMath(op, dst, src, self.rep == 0xf3), 32)
  }
  if b is (0x51 | 0x58 | 0x59 | 0x5c | 0x5d | 0x5e | 0x5f | 0xc2 | 0x2e | 0x2f) {
    if self.op16 && self.rep != 0 {
      raise Unsupported
    }
    let (dst, src) = self.xmm_pair()
    let w = if self.op16 || self.rep == 0xf2 { 64 } else { 32 }
    if b == 0x2e || b == 0x2f {
      if self.rep != 0 {
        raise Unsupported
      }
      return self.done(CompareFloat(dst, src, b == 0x2e), w)
    }
    let op = match b {
      0x51 => FSqrt
      0x58 => FAdd
      0x59 => FMul
      0x5c => FSub
      0x5d => FMin
      0x5e => FDiv
      0x5f => FMax
      _ => Predicate(self.byte() & 7)
    }
    return self.done(FloatMath(op, dst, src, self.rep != 0), w)
  }
  if b is (0xbc | 0xbd) || (b == 0xb8 && self.rep == 0xf3) {
    let kind = match b {
      0xb8 => Population
      0xbc => if self.rep == 0xf3 { Trailing } else { Forward }
      _ => if self.rep == 0xf3 { Leading } else { Reverse }
    }
    let m = self.byte()
    return self.done(Scan(kind, self.reg(m, width), self.rm(m, width)), width)
  }
  if b == 0xf0 && self.rep == 0xf2 && !self.op16 {
    let (dst, src) = self.xmm_pair()
    guard src is Mem(_) else { raise Invalid }
    return self.done(VectorMove(Xmm(dst), src, false), 128)
  }
  if b == 0x38 && self.rep == 0xf2 {
    let op = self.byte()
    guard op is (0xf0 | 0xf1) else { raise Unsupported }
    let bits = if op == 0xf0 { 8 } else { width }
    let m = self.byte()
    return self.done(Crc32(self.reg(m, 32), self.rm(m, bits)), bits)
  }
  // Only drop a redundant repeat on known scalar encodings.
  // The remaining SIMD maps and state operations still distinguish
  // mandatory prefixes from unavailable instructions.
  if self.rep != 0 &&
    !(
      b is (0x01 | 0x05 | 0x0b | 0x31 | 0xc0 | 0xc1 | 0xc3 | 0xc7) ||
      (b >= 0x40 && b <= 0x4f) ||
      (b >= 0x80 && b <= 0xbf && b != 0xae) ||
      (b >= 0xc8 && b <= 0xcf)
    ) {
    raise Unsupported
  }
  if b is (0xc4 | 0xc5) || (b == 0x3a && self.op16) {
    return self.lane_move(b)
  }
  if b == 0xf6 {
    return self.supplemental(0xf6)
  }
  if b == 0x3a {
    guard self.byte() == 0x0f else { raise Unsupported }
    let (dst, src) = self.mm_pair()
    return self.done(AlignMmx(dst, src, self.byte()), 64)
  }
  if b == 0x38 {
    let ext = self.byte()
    if ext is (0xf0 | 0xf1) {
      let m = self.byte()
      let reg = self.reg(m, width)
      let mem = self.rm(m, width)
      guard mem is Mem(_) else { raise Invalid }
      return self.done(
        if ext == 0xf0 { MoveSwap(reg, mem) } else { MoveSwap(mem, reg) },
        width,
      )
    }
    if ext <= 0xb || (ext >= 0x1c && ext <= 0x1e) {
      return self.supplemental(ext)
    }
    guard self.op16 else { raise Unsupported }
    if ext is (0x10 | 0x14 | 0x15 | 0x17 | 0x2a | 0x41) ||
      ((ext & 0xe0) == 0x20 && (ext & 15) <= 5) {
      let (dst, src) = self.xmm_pair()
      match ext {
        0x10 => return self.done(Blend(dst, src), 8)
        0x14 | 0x15 => return self.done(Blend(dst, src), 32 << (ext & 1))
        0x17 => return self.done(TestVector(dst, src), 128)
        0x2a => {
          guard src is Mem(_) else { raise Invalid }
          return self.done(VectorMove(Xmm(dst), src, true), 128)
        }
        0x41 => return self.done(MinPosition(dst, src), 16)
        _ => {
          let (from, to) = match ext & 15 {
            0 => (8, 16)
            1 => (8, 32)
            2 => (8, 64)
            3 => (16, 32)
            4 => (16, 64)
            _ => (32, 64)
          }
          return self.done(Widen(dst, src, from, ext < 0x30), to)
        }
      }
    }
    if ext == 0x2b {
      let (dst, src) = self.xmm_pair()
      return self.done(Narrow(Xmm(dst), src, false), 16)
    }
    return self.packed(0x100 + ext)
  }
  if (self.op16 || self.rep == 0) && b is (0x63 | 0x67 | 0x6b) {
    let (dst, src) = if self.op16 {
      let (i, s) = self.xmm_pair()
      (Xmm(i), s)
    } else {
      self.mm_pair()
    }
    return self.done(
      Narrow(dst, src, b != 0x67),
      if b == 0x6b {
        16
      } else {
        8
      },
    )
  }
  if (b >= 0x54 && b <= 0x57) || (self.op16 && packed_kind(b) is Some(_)) {
    return self.packed(b)
  }
  if b == 0x6e || b == 0x7e {
    if !self.op16 {
      raise Unsupported
    }
    let bits = if width == 64 { 64 } else { 32 }
    let m = self.byte()
    let xmm = Xmm(group(m) | ((self.rex & 4) << 1))
    let scalar = self.rm(m, bits)
    return self.done(
      if b == 0x6e {
        Move(xmm, scalar)
      } else {
        Move(scalar, xmm)
      },
      bits,
    )
  }
  if b >= 0x80 && b <= 0x8f {
    if !self.long_mode && self.op16 {
      raise Unsupported
    }
    return self.done(JumpIf(b & 15, self.signed(32)), width)
  }
  if b >= 0xc8 && b <= 0xcf && width != 16 {
    return self.done(ByteSwap(self.low(b, width)), width)
  }
  if b >= 0x40 && b <= 0x4f {
    let m = self.byte()
    return self.done(
      MoveIf(b & 15, self.reg(m, width), self.rm(m, width)),
      width,
    )
  }
  if b >= 0x90 && b <= 0x9f {
    return self.done(SetIf(b & 15, self.rm(self.byte(), 8)), 8)
  }
  match b {
    0x01 =>
      match self.byte() {
        0xd0 => self.done(ReadXcr, width)
        0xf9 => self.done(System(ReadClockAux), width)
        _ => raise Unsupported
      }
    0x05 if self.long_mode => self.done(System(Syscall), width)
    0x0b => self.done(Ud2, width)
    0xc3 if !self.op16 => {
      let m = self.byte()
      let dst = self.rm(m, width)
      guard dst is Mem(_) else { raise Invalid }
      self.done(Move(dst, self.reg(m, width)), width)
    }
    0xe7 if !self.op16 => {
      let m = self.byte()
      let dst = self.rm(m, 64)
      guard dst is Mem(_) else { raise Invalid }
      self.done(Mmx(dst, Mm(group(m)), None), 64)
    }
    0x2b | 0xe7 => {
      let (src, dst) = self.xmm_pair()
      guard dst is Mem(_) else { raise Invalid }
      self.done(VectorMove(dst, Xmm(src), true), 128)
    }
    0x31 => self.done(System(ReadClock), width)
    0xc7 => {
      let m = self.byte()
      if group(m) != 1 {
        raise Unsupported
      }
      guard self.rm(m, 64) is Mem(addr) else { raise Invalid }
      self.done(ComparePair(addr), if width == 64 { 128 } else { 64 })
    }
    0xa0 | 0xa1 | 0xa8 | 0xa9 =>
      self.done(
        SegmentStack(if b < 0xa8 { 4 } else { 5 }, (b & 1) != 0),
        if width == 16 {
          16
        } else if self.long_mode {
          64
        } else {
          32
        },
      )
    0xa2 => self.done(System(ProcessorId), width)
    0xa3 | 0xab | 0xb3 | 0xbb | 0xba => {
      let m = self.byte()
      if b == 0xba && group(m) < 4 {
        raise Invalid
      }
      let kind = match (if b == 0xba { group(m) } else { b >> 3 }) & 3 {
        0 => TestBit
        1 => SetBit
        2 => ResetBit
        _ => FlipBit
      }
      let dst = self.rm(m, width)
      let pos = if b == 0xba { Imm(self.imm(8)) } else { self.reg(m, width) }
      self.done(BitTest(kind, dst, pos), width)
    }
    0xa4 | 0xa5 | 0xac | 0xad => {
      let m = self.byte()
      let dst = self.rm(m, width)
      let src = self.reg(m, width)
      let count = if (b & 1) == 0 { Imm(self.imm(8)) } else { Reg(1) }
      self.done(
        Shift(
          if b < 0xac {
            DoubleLeft
          } else {
            DoubleRight
          },
          dst,
          count,
          Some(src),
        ),
        width,
      )
    }
    0xaf => {
      let m = self.byte()
      let dst = self.reg(m, width)
      self.done(SignedProduct(dst, dst, self.rm(m, width)), width)
    }
    0xae =>
      match self.byte() {
        m if m < 0xc0 && group(m) <= 1 => {
          guard self.rm(m, width) is Mem(addr) else { raise Invalid }
          self.done(X87(FxState(addr, group(m) == 1), 0), width)
        }
        0xe8 | 0xf0 | 0xf8 => self.done(Fence, width)
        m if m < 0xc0 && (group(m) == 2 || group(m) == 3) =>
          self.done(FloatControl(self.rm(m, 32), group(m) == 2, true), 32)
        _ => raise Unsupported
      }
    0xb0 | 0xb1 | 0xc0 | 0xc1 => {
      let bits = if (b & 1) == 0 { 8 } else { width }
      let m = self.byte()
      let dst = self.rm(m, bits)
      let src = self.reg(m, bits)
      self.done(
        if b < 0xc0 {
          CompareExchange(dst, src)
        } else {
          ExchangeAdd(dst, src)
        },
        bits,
      )
    }
    0xb6 | 0xb7 | 0xbe | 0xbf => {
      let bits = if (b & 1) == 0 { 8 } else { 16 }
      let m = self.byte()
      self.done(
        Extend(self.reg(m, width), self.rm(m, bits), bits, b >= 0xbe),
        width,
      )
    }
    _ => raise Unsupported
  }
}

///|
/// Read a single instruction without fetching padding or subsequent bytes.
pub fn decode(
  code : Bytes,
  at : Int32,
  long_mode~ : Bool = true,
) -> Instruction raise DecodeError {
  let r : Reader[Slice] = {
    source: { code, begin: at, pos: at, },
    long_mode,
    addr: false,
    op16: false,
    rex: 0,
    rep: 0,
    locked: false,
    segment: Flat,
  }
  let b = r.prefixes()
  r.opcode(b)
}

///|
/// Enter the shared rules after an independent prefix scan. The source
/// owns the bounded cursor, including the already consumed opcode.
pub fn[S : Encoding] match_opcode(
  source : S,
  b : Int32,
  long_mode : Bool,
  addr : Bool,
  op16 : Bool,
  rex : Int32,
  rep : Int32,
  locked : Bool,
  segment : Segment,
) -> Instruction raise DecodeError {
  let r : Reader[S] = {
    source,
    long_mode,
    addr,
    op16,
    rex,
    rep,
    locked,
    segment,
  }
  r.opcode(b)
}

///|
fn[S : Encoding] Reader::opcode(
  r : Reader[S],
  b : Int32,
) -> Instruction raise DecodeError {
  let long_mode = r.long_mode
  let w = if (r.rex & 8) != 0 { 64 } else if r.op16 { 16 } else { 32 }
  let stack = if w == 16 { 16 } else if long_mode { 64 } else { 32 }
  let short = if (b & 1) == 0 { 8 } else { w }
  if b == 0x0f {
    return r.extended(w)
  }
  if b == 0xc4 || b == 0xc5 {
    return r.vex(b)
  }
  if b is (0xa4 | 0xa5 | 0xa6 | 0xa7 | 0xaa | 0xab | 0xac | 0xad | 0xae | 0xaf) {
    let kind = match b & 0xfe {
      0xa4 => Movs
      0xa6 => Cmps
      0xaa => Stos
      0xac => Lods
      _ => Scas
    }
    return r.done(
      StringOp(kind, r.address_bits(), r.data_segment(6), r.rep),
      short,
    )
  }
  // String, VEX and multi-byte opcodes consumed their mandatory
  // prefixes above. On the remaining legacy forms, REPNE/REP add
  // to the instruction length but introduce no count or flag update.
  // LOCK is still checked independently by done().
  if b < 0x40 && (b & 7) < 6 {
    let op = alu(group(b))
    if (b & 4) != 0 {
      return r.done(Binary(op, Reg(0), r.literal(short)), short)
    }
    let m = r.byte()
    let reg = r.reg(m, short)
    let rm = r.rm(m, short)
    let (dst, src) = if (b & 2) == 0 { (rm, reg) } else { (reg, rm) }
    return r.done(Binary(op, dst, src), short)
  }
  if b >= 0x40 && b < 0x50 {
    return r.done(Unary(if b < 0x48 { Inc } else { Dec }, r.low(b, w)), w)
  }
  if b >= 0x50 && b < 0x60 {
    let reg = r.low(b, stack)
    return r.done(if b < 0x58 { Push(reg) } else { Pop(reg) }, stack)
  }
  if b >= 0x70 && b < 0x80 {
    return r.done(JumpIf(b & 15, r.signed(8)), w)
  }
  if b >= 0x90 && b <= 0x97 {
    let reg = r.low(b, w)
    return r.done(if reg == Reg(0) { Nop } else { Exchange(Reg(0), reg) }, w)
  }
  if b >= 0xb0 && b < 0xc0 {
    let bits = if b < 0xb8 { 8 } else { w }
    return r.done(Move(r.low(b, bits), Imm(r.imm(bits))), bits)
  }
  match b {
    0xc0 | 0xc1 | 0xd0 | 0xd1 | 0xd2 | 0xd3 => {
      let m = r.byte()
      let dst = r.rm(m, short)
      let count = if b < 0xd0 {
        Imm(r.imm(8))
      } else if b < 0xd2 {
        Imm(1UL)
      } else {
        Reg(1)
      }
      let kind : ShiftKind = match group(m) {
        0 => RotateLeft
        1 => RotateRight
        2 => ThroughLeft
        3 => ThroughRight
        4 | 6 => Left
        5 => Right
        _ => Arithmetic
      }
      r.done(Shift(kind, dst, count, None), short)
    }
    0xd8..<=0xdf => r.x87(b, w)
    0x06 | 0x07 | 0x0e | 0x16 | 0x17 | 0x1e | 0x1f if !long_mode =>
      r.done(SegmentStack(b >> 3, (b & 1) != 0), stack)
    0x8c | 0x8e => {
      let m = r.byte()
      let segment = group(m)
      if segment >= 6 || (b == 0x8e && segment == 1) {
        raise Invalid
      }
      let width = if b == 0x8c && m >= 0xc0 { w } else { 16 }
      r.done(SegmentMove(segment, r.rm(m, width), b == 0x8e), width)
    }
    0x9b => r.done(WaitFpu, w)
    0x60 | 0x61 if !long_mode => r.done(StackAll(b == 0x61), stack)
    0x9c | 0x9d => r.done(FlagMove(b == 0x9d, true), stack)
    0x9e | 0x9f => r.done(FlagMove(b == 0x9e, false), 8)
    0xf5 | 0xf8 | 0xf9 =>
      r.done(CarryFlag(if b == 0xf5 { -1 } else { b & 1 }), 1)
    0x27 | 0x2f | 0x37 | 0x3f if !long_mode =>
      r.done(DecimalAdjust(b >= 0x30, (b & 8) != 0), 8)
    0xd4 | 0xd5 if !long_mode =>
      r.done(AdjustRadix(b == 0xd4, r.imm(8)), 8)
    0xd6 if !long_mode => r.done(Salc, 8)
    0xd7 =>
      r.done(
        Xlat({
          base: 3,
          index: -1,
          shift: 0,
          displacement: 0,
          address_bits: r.address_bits(),
          segment: r.data_segment(-1),
        }),
        8,
      )
    0xc9 => r.done(Leave, stack)
    0xca | 0xcb | 0xcf =>
      r.done(
        FarReturn(if b == 0xca { r.imm(16).to_int() } else { 0 }, b == 0xcf),
        w,
      )
    0xea if !long_mode => r.done(FarImmediate(r.imm(w), r.imm(16).to_int()), w)
    0xa0 | 0xa1 | 0xa2 | 0xa3 =>
      r.done(
        MoveOffset(r.imm(r.address_bits()), r.data_segment(-1), b >= 0xa2),
        short,
      )
    0x98 => r.done(Extend(Reg(0), Reg(0), w / 2, true), w)
    0x99 => r.done(ExtendPair, w)
    0xfc | 0xfd => r.done(Direction(b == 0xfd), w)
    0xcc => r.done(System(Breakpoint), w)
    0xcd if r.byte() == 3 => r.done(System(Interrupt3), w)
    0xce if !long_mode => r.done(System(InterruptOverflow), w)
    0xf1 => r.done(System(Interrupt1), w)
    0x63 if long_mode => {
      let m = r.byte()
      let dst = r.reg(m, w)
      if w == 64 {
        r.done(Extend(dst, r.rm(m, 32), 32, true), 64)
      } else {
        // Without REX.W the source and destination widths match.
        r.done(Move(dst, r.rm(m, w)), w)
      }
    }
    0x63 => {
      let m = r.byte()
      r.done(AdjustPrivilege(r.rm(m, 16), r.reg(m, 16)), 16)
    }
    0x69 | 0x6b => {
      let m = r.byte()
      let src = r.rm(m, w)
      let n = if b == 0x69 {
        r.literal(w)
      } else {
        Imm(r.signed(8).to_int64().reinterpret_as_uint64())
      }
      r.done(SignedProduct(r.reg(m, w), src, n), w)
    }
    0x68 => r.done(Push(r.literal(stack)), stack)
    0x6a =>
      r.done(Push(Imm(r.signed(8).to_int64().reinterpret_as_uint64())), stack)
    0x80 | 0x81 | 0x82 | 0x83 => {
      if b == 0x82 && long_mode {
        raise Invalid
      }
      let m = r.byte()
      let dst = r.rm(m, short)
      let src = if b == 0x83 {
        Imm(r.signed(8).to_int64().reinterpret_as_uint64())
      } else {
        r.literal(short)
      }
      r.done(Binary(alu(group(m)), dst, src), short)
    }
    0x84 | 0x85 | 0x86 | 0x87 | 0x88 | 0x89 | 0x8a | 0x8b => {
      let m = r.byte()
      let reg = r.reg(m, short)
      let rm = r.rm(m, short)
      let op : Op = match b {
        0x84 | 0x85 => Binary(Test, rm, reg)
        0x86 | 0x87 => Exchange(rm, reg)
        0x88 | 0x89 => Move(rm, reg)
        _ => Move(reg, rm)
      }
      r.done(op, short)
    }
    0x8f => {
      let m = r.byte()
      if group(m) != 0 {
        raise Unsupported
      }
      r.done(Pop(r.rm(m, stack)), stack)
    }
    0x8d => {
      let m = r.byte()
      guard r.rm(m, w) is Mem(addr) else { raise Invalid }
      r.done(Lea(r.reg(m, w), addr), w)
    }
    0xa8 | 0xa9 => r.done(Binary(Test, Reg(0), r.literal(short)), short)
    0xc2 | 0xc3 => {
      if stack == 16 {
        raise Unsupported
      }
      r.done(Ret(if b == 0xc2 { r.imm(16).to_int() } else { 0 }), stack)
    }
    0xc6 | 0xc7 => {
      let m = r.byte()
      if group(m) != 0 {
        raise Unsupported
      }
      let dst = r.rm(m, short)
      r.done(Move(dst, r.literal(short)), short)
    }
    0xe0 | 0xe1 | 0xe2 | 0xe3 =>
      r.done(CountBranch(b & 3, r.signed(8)), r.address_bits())
    0xe8 | 0xe9 => {
      if !long_mode && r.op16 {
        raise Unsupported
      }
      let offset = r.signed(32)
      r.done(
        if b == 0xe8 { Call(offset) } else { Jump(offset) },
        if long_mode { 64 } else { 32 },
      )
    }
    0xeb => r.done(Jump(r.signed(8)), w)
    0xf6 | 0xf7 => {
      let m = r.byte()
      let dst = r.rm(m, short)
      match group(m) {
        0 | 1 => r.done(Binary(Test, dst, r.literal(short)), short)
        2 => r.done(Unary(Not, dst), short)
        3 => r.done(Unary(Neg, dst), short)
        6 | 7 => r.done(Divide(dst, group(m) == 7), short)
        4 | 5 => r.done(Multiply(dst, group(m) == 5), short)
        _ => raise Unsupported
      }
    }
    0xfe | 0xff => {
      let m = r.byte()
      match group(m) {
        0 | 1 =>
          r.done(
            Unary(if group(m) == 0 { Inc } else { Dec }, r.rm(m, short)),
            short,
          )
        2 | 4 if b == 0xff && (long_mode || stack != 16) => {
          // As for E8/E9, a near target in long mode is a full RIP.
          let bits = if long_mode { 64 } else { stack }
          r.done(Indirect(r.rm(m, bits), group(m) == 2), bits)
        }
        5 if b == 0xff => {
          guard r.rm(m, w) is Mem(addr) else { raise Invalid }
          r.done(FarJump(addr), w)
        }
        6 if b == 0xff => r.done(Push(r.rm(m, stack)), stack)
        _ => raise Unsupported
      }
    }
    _ => raise Unsupported
  }
}
