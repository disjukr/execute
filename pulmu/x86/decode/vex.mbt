// SPDX-License-Identifier: MIT

///|
/// Decode the non-destructive packed forms. Unimplemented opcode maps
/// (including valid scalar instructions) must remain side exits.
fn[S : Encoding] Reader::vex(
  self : Reader[S],
  lead : Int32,
) -> Instruction raise DecodeError {
  let prefix = self.byte()
  if !self.long_mode && (prefix & 0xc0) != 0xc0 {
    // These are legacy LES/LDS encodings.
    raise Unsupported
  }
  if self.op16 || self.rep != 0 || self.locked || self.rex != 0 {
    raise Invalid
  }
  let long = lead == 0xc4
  let map = if long { prefix & 31 } else { 1 }
  let vex = if long { self.byte() } else { prefix }
  let encoded = (vex >> 3) & 15
  let left = (encoded ^ 15) & (if self.long_mode { 15 } else { 7 })
  let wide = (vex & 4) != 0
  let pp = vex & 3
  if self.long_mode {
    // Inverted R/X/B use the same positions as the REX addressing bits.
    self.rex = 0x40 | (((prefix ^ 0xe0) >> 5) & (if long { 7 } else { 4 }))
  }
  let opcode = self.byte()
  if map == 1 && opcode == 0x77 && pp == 0 {
    guard encoded == 15 else { raise Invalid }
    return self.done(Vzero(wide), 128)
  }
  if map == 1 &&
    (
      (opcode is (0x10 | 0x11 | 0x28 | 0x29) && pp <= 1) ||
      (opcode is (0x6f | 0x7f) && pp is (1 | 2))
    ) {
    guard encoded == 15 else { raise Invalid }
    let (reg, rm) = self.xmm_pair()
    let aligned = opcode is (0x28 | 0x29) ||
      (opcode is (0x6f | 0x7f) && pp == 1)
    let (dest, source) : (Operand, Operand) = if opcode is (0x11 | 0x29 | 0x7f) {
      (rm, Xmm(reg))
    } else {
      (Xmm(reg), rm)
    }
    return self.done(Vex(Copy(aligned), dest, 0, source, wide), 128)
  }
  if map == 2 && opcode == 0 && pp == 1 {
    let (reg, rm) = self.xmm_pair()
    return self.done(Vex(SwizzleBytes, Xmm(reg), left, rm, wide), 8)
  }
  if map == 1 &&
    (
      (opcode == 0x70 && pp != 0) ||
      (opcode is (0x14 | 0x15 | 0xc6) && pp <= 1) ||
      (
        opcode is (0x60 | 0x61 | 0x62 | 0x68 | 0x69 | 0x6a | 0x6c | 0x6d) &&
        pp == 1
      )
    ) {
    if opcode == 0x70 && encoded != 15 {
      raise Invalid
    }
    let (reg, rm) = self.xmm_pair()
    let rep = if pp == 2 { 0xf3 } else if pp == 3 { 0xf2 } else { 0 }
    let imm = if opcode is (0x70 | 0xc6) { self.byte() } else { 0 }
    let (lo, hi) = rearrange_masks(opcode, pp == 1, rep, imm)
    // VSHUFPD selects the upper lane with bits 2 and 3.
    let (u, v) = if wide && opcode == 0xc6 && pp == 1 {
      rearrange_masks(opcode, true, 0, imm >> 2)
    } else {
      (lo, hi)
    }
    return self.done(
      Vex(Rearrange(lo, hi, u, v), Xmm(reg), left, rm, wide),
      128,
    )
  }
  if map == 1 && pp <= 1 && opcode is (0x51 | 0x58 | 0x59 | 0x5c | 0x5e) {
    if opcode == 0x51 && encoded != 15 {
      raise Invalid
    }
    let kind : FloatOp = match opcode {
      0x51 => FSqrt
      0x58 => FAdd
      0x59 => FMul
      0x5c => FSub
      _ => FDiv
    }
    let (reg, rm) = self.xmm_pair()
    return self.done(
      Vex(Arithmetic(kind), Xmm(reg), left, rm, wide),
      if pp == 0 {
        32
      } else {
        64
      },
    )
  }
  guard map is (1 | 2) &&
    (pp == 1 || (pp == 0 && map == 1 && opcode >= 0x54 && opcode <= 0x57)) &&
    packed_kind(opcode + (map - 1) * 256) is Some((kind, width)) else {
    raise Unsupported
  }
  let (reg, rm) = self.xmm_pair()
  self.done(Vex(Integer(kind), Xmm(reg), left, rm, wide), width)
}
