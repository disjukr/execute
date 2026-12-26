// SPDX-License-Identifier: MIT

///|
fn[S : Encoding] Reader::convert(
  self : Reader[S],
  b : Int32,
  w : Int32,
) -> Instruction raise DecodeError {
  if self.op16 && self.rep != 0 {
    raise Unsupported
  }
  if b is (0x2a | 0x2c | 0x2d) {
    if self.rep == 0 {
      raise Unsupported
    }
    let real = if self.rep == 0xf3 { @fp.F32 } else { @fp.F64 }
    let integer = if w == 64 { @fp.I64 } else { @fp.I32 }
    if b == 0x2a {
      let m = self.byte()
      let dst = Xmm(group(m) | ((self.rex & 4) << 1))
      return self.done(Convert(dst, self.rm(m, w), integer, real, 1, false), w)
    }
    let (dst, src) = self.xmm_pair()
    return self.done(Convert(Reg(dst), src, real, integer, 1, b == 0x2c), w)
  }
  let (idx, src) = self.xmm_pair()
  let dst = Xmm(idx)
  let op = match b {
    0x5a =>
      if self.op16 || self.rep == 0xf2 {
        Convert(
          dst,
          src,
          @fp.F64,
          @fp.F32,
          if self.op16 {
            2
          } else {
            1
          },
          false,
        )
      } else {
        Convert(
          dst,
          src,
          @fp.F32,
          @fp.F64,
          if self.rep == 0 {
            2
          } else {
            1
          },
          false,
        )
      }
    0x5b if self.rep != 0xf2 =>
      if self.rep == 0xf3 || self.op16 {
        Convert(dst, src, @fp.F32, @fp.I32, 4, self.rep == 0xf3)
      } else {
        Convert(dst, src, @fp.I32, @fp.F32, 4, false)
      }
    0xe6 if self.rep == 0xf3 => Convert(dst, src, @fp.I32, @fp.F64, 2, false)
    0xe6 if self.op16 || self.rep == 0xf2 =>
      Convert(dst, src, @fp.F64, @fp.I32, 2, self.op16)
    _ => raise Unsupported
  }
  self.done(op, 128)
}
