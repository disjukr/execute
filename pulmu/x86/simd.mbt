// SPDX-License-Identifier: MIT

///|
fn[S : Encoding] Reader::xmm_pair(
  self : Reader[S],
) -> (Int32, Operand) raise DecodeError {
  let m = self.byte()
  let dst = group(m) | ((self.rex & 4) << 1)
  let src = match self.rm(m, 128) {
    Reg(i) => Xmm(i)
    mem => mem
  }
  (dst, src)
}

///|
fn[S : Encoding] Reader::lane_move(
  self : Reader[S],
  b : Int32,
) -> Instruction raise DecodeError {
  if b == 0xc5 {
    let m = self.byte()
    guard m >= 192 else { raise Invalid }
    let src = if self.op16 {
      Xmm((m & 7) | ((self.rex & 1) << 3))
    } else {
      Mm(m & 7)
    }
    return self.done(ExtractLane(self.reg(m, 32), src, self.byte()), 16)
  }
  let opcode = if b == 0xc4 { b } else { self.byte() }
  if opcode is (0xc | 0xd | 0xe | 0xf | 0x21) {
    let (dst, src) = self.xmm_pair()
    let imm = self.byte()
    if opcode == 0xf {
      return self.done(AlignRight(dst, src, imm), 128)
    }
    if opcode == 0x21 {
      return self.done(InsertFloat(dst, src, imm), 32)
    }
    let bytes = if opcode == 0xe { 2 } else if opcode == 0xd { 8 } else { 4 }
    return self.shuffle(dst, src, i => {
      if (imm & (1 << (i / bytes))) != 0 {
        i + 16
      } else {
        i
      }
    })
  }
  if opcode == 0x42 {
    let (dst, src) = self.xmm_pair()
    return self.done(MultipleSad(dst, src, self.byte() & 7), 16)
  }
  if opcode == 0x40 || opcode == 0x41 {
    let (dst, src) = self.xmm_pair()
    return self.done(Dot(dst, src, self.byte()), 32 << (opcode & 1))
  }
  if opcode >= 8 && opcode <= 11 {
    let (dst, src) = self.xmm_pair()
    return self.done(
      RoundFloat(dst, src, self.byte() & 15, opcode >= 10),
      32 << (opcode & 1),
    )
  }
  if opcode >= 0x60 && opcode <= 0x63 {
    let (dst, src) = self.xmm_pair()
    let code = ((opcode & 3) << 7) | (self.byte() & 127)
    return self.done(
      CompareText(dst, src, code),
      if (self.rex & 8) == 0 {
        32
      } else {
        64
      },
    )
  }
  let width = match opcode {
    0x14 | 0x20 => 8
    0x15 | 0xc4 => 16
    0x16 | 0x22 => if (self.rex & 8) == 0 { 32 } else { 64 }
    0x17 => 32
    _ => raise Unsupported
  }
  let m = self.byte()
  let reg = if self.op16 {
    Xmm(group(m) | ((self.rex & 4) << 1))
  } else {
    Mm(group(m))
  }
  // PINSRB reads the low byte of a 32-bit register, including ESP..EDI.
  let rm = self.rm(m, 32)
  let lane = self.byte()
  self.done(
    if opcode < 0x20 {
      ExtractLane(rm, reg, lane)
    } else {
      InsertLane(reg, rm, lane)
    },
    width,
  )
}

///|
fn[S : Encoding] Reader::half_move(
  self : Reader[S],
  b : Int32,
) -> Instruction raise DecodeError {
  let (reg, rm) = self.xmm_pair()
  let high = (b & 4) != 0
  if self.rep != 0 {
    if self.op16 || (b & 1) != 0 {
      raise Invalid
    }
    if self.rep == 0xf2 {
      if high {
        raise Invalid
      }
      return self.done(DupLow(reg, rm), 64)
    }
    let start = if high { 20 } else { 16 }
    return self.shuffle(reg, rm, i => start + (i & 11))
  }
  if (b & 1) != 0 {
    if rm is Xmm(_) {
      raise Invalid
    }
    return self.done(MoveHalf(rm, Xmm(reg), high), 64)
  }
  if self.op16 && rm is Xmm(_) {
    raise Invalid
  }
  self.done(MoveHalf(Xmm(reg), rm, high), 64)
}

///|
fn[S : Encoding] Reader::vector_move(
  self : Reader[S],
  b : Int32,
) -> Instruction raise DecodeError {
  if self.op16 && self.rep != 0 {
    raise Unsupported
  }
  let (dst, src) = self.xmm_pair()
  let (to, from) = if b is (0x6f | 0x10 | 0x28 | 0x7e) {
    (Xmm(dst), src)
  } else {
    (src, Xmm(dst))
  }
  if b == 0x7e || b == 0xd6 {
    return self.done(ScalarMove(to, from, true), 64)
  }
  if b is (0x10 | 0x11) && self.rep != 0 {
    return self.done(
      ScalarMove(to, from, false),
      if self.rep == 0xf3 {
        32
      } else {
        64
      },
    )
  }
  let integer = b is (0x6f | 0x7f)
  if integer {
    if !self.op16 && self.rep != 0xf3 {
      raise Unsupported
    }
  } else if self.rep != 0 {
    raise Unsupported
  }
  self.done(
    VectorMove(
      to,
      from,
      if integer {
        self.op16
      } else {
        b == 0x28 || b == 0x29
      },
    ),
    128,
  )
}

// 0x100..0x1ff denotes the 0f 38 map. The legacy SSE2 integer
// operations need a 66 prefix to distinguish them from MMX.

///|
pub fn packed_kind(b : Int32) -> (Packed, Int32)? {
  match b {
    0x54 | 0xdb => Some((And, 64))
    0x55 | 0xdf => Some((AndNot, 64))
    0x56 | 0xeb => Some((Or, 64))
    0x57 | 0xef => Some((Xor, 64))
    0xfc => Some((Add, 8))
    0xfd => Some((Add, 16))
    0xfe => Some((Add, 32))
    0xd4 => Some((Add, 64))
    0xf8 => Some((Sub, 8))
    0xf9 => Some((Sub, 16))
    0xfa => Some((Sub, 32))
    0xfb => Some((Sub, 64))
    0xe4 => Some((MulHighU, 16))
    0xe5 => Some((MulHighS, 16))
    0xf5 => Some((MultiplyAdd, 32))
    0xf4 => Some((MulEvenU, 64))
    0x128 => Some((MulEvenS, 64))
    0xd5 => Some((Mul, 16))
    0x140 => Some((Mul, 32))
    0x74 => Some((Equal, 8))
    0x75 => Some((Equal, 16))
    0x76 => Some((Equal, 32))
    0x129 => Some((Equal, 64))
    0x64 => Some((Greater, 8))
    0x65 => Some((Greater, 16))
    0x66 => Some((Greater, 32))
    0x137 => Some((Greater, 64))
    0x138 => Some((MinS, 8))
    0x139 => Some((MinS, 32))
    0x13a => Some((MinU, 16))
    0x13b => Some((MinU, 32))
    0x13c => Some((MaxS, 8))
    0x13d => Some((MaxS, 32))
    0x13e => Some((MaxU, 16))
    0x13f => Some((MaxU, 32))
    0xda => Some((MinU, 8))
    0xde => Some((MaxU, 8))
    0xea => Some((MinS, 16))
    0xee => Some((MaxS, 16))
    0xe0 => Some((Average, 8))
    0xe3 => Some((Average, 16))
    0xdc => Some((AddSatU, 8))
    0xdd => Some((AddSatU, 16))
    0xd8 => Some((SubSatU, 8))
    0xd9 => Some((SubSatU, 16))
    0xec => Some((AddSatS, 8))
    0xed => Some((AddSatS, 16))
    0xe8 => Some((SubSatS, 8))
    0xe9 => Some((SubSatS, 16))
    _ => None
  }
}

///|
fn[S : Encoding] Reader::packed(
  self : Reader[S],
  b : Int32,
) -> Instruction raise DecodeError {
  guard packed_kind(b) is Some((op, width)) else { raise Unsupported }
  let (dst, src) = self.xmm_pair()
  self.done(PackedOp(op, dst, src), width)
}

///|
fn[S : Encoding] Reader::mmx(
  self : Reader[S],
  b : Int32,
  w : Int32,
) -> Instruction raise DecodeError {
  let m = self.byte()
  let reg = Mm(group(m))
  let general = b == 0x6e || b == 0x7e
  let bits = if general && w != 64 { 32 } else { 64 }
  let rm = match self.rm(m, bits) {
    Reg(i) if !general => Mm(i & 7)
    other => other
  }
  if packed_kind(b) is Some((kind, lanes)) {
    return self.done(Mmx(reg, rm, Some(kind)), lanes)
  }
  self.done(
    if b == 0x7f || b == 0x7e {
      Mmx(rm, reg, None)
    } else {
      Mmx(reg, rm, None)
    },
    bits,
  )
}

///|
fn[S : Encoding] Reader::mm_pair(
  self : Reader[S],
) -> (Operand, Operand) raise DecodeError {
  let m = self.byte()
  let src = match self.rm(m, 64) {
    Reg(i) => Mm(i & 7)
    other => other
  }
  (Mm(group(m)), src)
}

///|
fn[S : Encoding] Reader::supplemental(
  self : Reader[S],
  op : Int32,
) -> Instruction raise DecodeError {
  let (dst, src) = if self.op16 {
    let (i, src) = self.xmm_pair()
    (Xmm(i), src)
  } else {
    self.mm_pair()
  }
  if op == 0 {
    return self.done(Swizzle(dst, src), if self.op16 { 128 } else { 64 })
  }
  let w = match op {
    0x08 | 0x1c => 8
    0x02 | 0x06 | 0x0a | 0x1e => 32
    0xf6 => 64
    _ => 16
  }
  self.done(Supplemental(op, dst, src), w)
}
