// SPDX-License-Identifier: MIT

///|
/// Select bytes from the concatenated destination and source registers.
/// The two selectors map directly to the immediate of i8x16.shuffle.
fn[S : Encoding] Reader::shuffle(
  self : Reader[S],
  dst : Int32,
  src : Operand,
  select : (Int32) -> Int32,
) -> Instruction raise DecodeError {
  let (lo, hi) = shuffle_masks(select)
  self.done(Shuffle(Xmm(dst), src, lo, hi), 128)
}

///|
fn shuffle_masks(select : (Int32) -> Int32) -> (UInt64, UInt64) {
  let mut lo = 0UL
  let mut hi = 0UL
  for i in 0..<8 {
    lo = lo | (select(i).to_uint64() << (8 * i))
    hi = hi | (select(i + 8).to_uint64() << (8 * i))
  }
  (lo, hi)
}

///|
/// SSE and VEX share the byte numbering inside a 128-bit lane.
fn rearrange_masks(
  b : Int32,
  op16 : Bool,
  rep : Int32,
  imm : Int32,
  half~ : Int32 = 8,
) -> (UInt64, UInt64) {
  match b {
    0x70 =>
      shuffle_masks(i => {
        if rep == 0 {
          16 + ((imm >> (i / 4 * 2)) & 3) * 4 + (i & 3)
        } else if (i >= 8) == (rep == 0xf3) {
          16 + (i & 8) + ((imm >> (i & 6)) & 3) * 2 + (i & 1)
        } else {
          16 + i
        }
      })
    0xc6 => {
      let w = if op16 { 8 } else { 4 }
      shuffle_masks(i => {
        let n = if w == 8 {
          (imm >> (i / 8)) & 1
        } else {
          (imm >> (i / 4 * 2)) & 3
        }
        i / 8 * 16 + n * w + i % w
      })
    }
    _ => {
      let start = if b is (0x15 | 0x68 | 0x69 | 0x6a | 0x6d) { half } else { 0 }
      let w = match b {
        0x14 | 0x15 => if op16 { 8 } else { 4 }
        0x6c | 0x6d => 8
        _ => 1 << (b & 3)
      }
      shuffle_masks(i => start + ((i / w) & 1) * 16 + i / (2 * w) * w + i % w)
    }
  }
}

///|
fn[S : Encoding] Reader::rearrange(
  self : Reader[S],
  b : Int32,
) -> Instruction raise DecodeError {
  let mmx = !self.op16 && self.rep == 0 && b >= 0x60 && b != 0xc6
  fn vector(i : Int32) -> Operand {
    if mmx {
      Mm(i & 7)
    } else {
      Xmm(i)
    }
  }
  if b is (0x71 | 0x72 | 0x73) {
    let m = self.byte()
    guard self.rm(m, 128) is Reg(dst) else { raise Invalid }
    let sub = group(m)
    let n = self.byte()
    if !mmx && b == 0x73 && (sub == 3 || sub == 7) {
      let delta = if sub == 3 { n } else { -n }
      return self.shuffle(dst, Imm(0UL), i => {
        if i + delta < 0 || i + delta >= 16 {
          16
        } else {
          i + delta
        }
      })
    }
    let kind = match sub {
      2 => Right
      4 if b != 0x73 => Arithmetic
      6 => Left
      _ => raise Invalid
    }
    return self.done(
      PackedShift(kind, vector(dst), Imm(n.to_uint64())),
      16 << (b - 0x71),
    )
  }
  let (dst, src) = self.xmm_pair()
  match b {
    0x50 | 0xd7 => {
      guard src is Xmm(i) else { raise Invalid }
      self.done(
        MoveMask(dst, vector(i)),
        if b == 0xd7 {
          8
        } else if self.op16 {
          64
        } else {
          32
        },
      )
    }
    0xd1 | 0xd2 | 0xd3 | 0xe1 | 0xe2 | 0xf1 | 0xf2 | 0xf3 => {
      let kind = if b >= 0xf0 {
        Left
      } else if b >= 0xe0 {
        Arithmetic
      } else {
        Right
      }
      let count = if src is Xmm(i) { vector(i) } else { src }
      self.done(PackedShift(kind, vector(dst), count), 8 << (b & 3))
    }
    _ => {
      if b == 0x70 && self.op16 && self.rep != 0 {
        raise Unsupported
      }
      let imm = if b is (0x70 | 0xc6) { self.byte() } else { 0 }
      if mmx {
        let source = if src is Xmm(i) { vector(i) } else { src }
        // PSHUFW uses the same four selectors as the low half of PSHUFLW.
        // PUNPCKL consumes only the low dword, even from memory.
        let (map, width) = if b == 0x70 {
          (rearrange_masks(b, false, 0xf2, imm).0, 64)
        } else {
          let size = if b >= 0x68 { 64 } else { 32 }
          (rearrange_masks(b, false, 0, 0, half=4).0, size)
        }
        return self.done(Shuffle(vector(dst), source, map, 0UL), width)
      }
      let (lo, hi) = rearrange_masks(b, self.op16, self.rep, imm)
      self.done(Shuffle(Xmm(dst), src, lo, hi), 128)
    }
  }
}
