// SPDX-License-Identifier: MIT

///|
/// A selector can encode 256 different source maps. Use distinct
/// non-identity masks for the template so select_bytes retains the
/// shuffle node. The handler reads the real maps from the operands.
const MAP0 = 0x0102030405060708UL

///|
const MAP1 = 0x1112131415161718UL

///|
const MAP2 = 0x090a0b0c0d0e0f10UL

///|
const MAP3 = 0x191a1b1c1d1e1f00UL

///|
fn vectors(c : Catalog) -> Unit {
  let d = @handler.FIRST
  let l = d + 1
  for aligned in [false, true] {
    for (dst, src) in [(x0, x1), (x0, mem), (mem, x1)] {
      c.add(VectorMove(dst, src, aligned), 128)
      c.add(MoveHalf(dst, src, aligned), 64)
      c.add(ScalarMove(dst, src, aligned), 64)
      if !aligned {
        c.add(ScalarMove(dst, src, false), 32)
      }
    }
  }
  for w in [32, 64] {
    for (dst, src) in [(x0, r1), (x0, mem), (r0, x1), (mem, x1)] {
      c.add(Move(dst, src), w)
    }
    for (dst, src) in [(mm0, r1), (r0, mm1), (mm0, mem), (mem, mm1)] {
      c.add(Mmx(dst, src, None), w)
    }
  }
  c.add(Mmx(mm0, mm1, None), 64)
  for w in [8, 16, 32, 64] {
    if w != 16 {
      c.add(MoveMask(d, x1), w)
    }
    for i in 0..<(128 / w) {
      for dst in [r0, mem] {
        c.add(ExtractLane(dst, x1, i), w)
      }
      for src in [r1, mem] {
        c.add(InsertLane(x0, src, i), w)
      }
      if w == 16 {
        c.add(ExtractLane(r0, mm1, i), w)
        for src in [r1, mem] {
          c.add(InsertLane(mm0, src, i), w)
        }
      }
    }
  }
  for s in [x1, mem] {
    c.add(DupLow(d, s), 64)
    c.add(TestVector(d, s), 128)
    c.add(MinPosition(d, s), 16)
    c.add(Swizzle(x0, s), 128)
    c.add(Shuffle(x0, s, MAP0, MAP1), 128)
    for k in 0..<8 {
      c.add(MultipleSad(d, s, k), 16)
    }
    for k in 0..<(if s == mem { 64 } else { 256 }) {
      c.add(InsertFloat(d, s, k), 32)
    }
    for n in 0..<33 {
      c.add(AlignRight(d, s, n), 128)
    }
    for w in [8, 32, 64] {
      c.add(Blend(d, s), w)
    }
    for signed in [false, true] {
      for w in [8, 16] {
        c.add(Narrow(x0, s, signed), w)
      }
      for from in [8, 16, 32] {
        for to in [16, 32, 64] {
          if to > from {
            c.add(Widen(d, s, from, signed), to)
          }
        }
      }
    }
    for k in 0..<512 {
      if (k & 0x1c1) != k {
        continue
      }
      for w in [32, 64] {
        c.add(CompareText(d, s, k), w)
      }
    }
  }
  c.add(Shuffle(x0, Imm(0UL), MAP0, MAP1), 128)
  c.add(MoveMask(d, mm1), 8)
  for s in [mm1, mem] {
    c.add(Swizzle(mm0, s), 64)
    for w in [32, 64] {
      c.add(Shuffle(mm0, s, MAP0, 0UL), w)
    }
    c.add(Narrow(mm0, s, true), 8)
    c.add(Narrow(mm0, s, false), 8)
    c.add(Narrow(mm0, s, true), 16)
    for n in 0..<17 {
      c.add(AlignMmx(mm0, s, n), 64)
    }
  }
  for (dst, reg) in [(x0, x1), (mm0, mm1)] {
    for s in [reg, mem, @x86.Imm(FIELD)] {
      for w in [16, 32, 64] {
        for i in 0..<(if w == 64 { 2 } else { 3 }) {
          c.add(PackedShift(@handler.shifts[i], dst, s), w)
        }
      }
    }
  }
  for op in [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 0x1c, 0x1d, 0x1e, 0xf6] {
    let w = match op {
      0x08 | 0x1c => 8
      0x02 | 0x06 | 0x0a | 0x1e => 32
      0xf6 => 64
      _ => 16
    }
    for (dst, src) in [(mm0, mm1), (mm0, mem), (x0, x1), (x0, mem)] {
      c.add(Supplemental(op, dst, src), w)
    }
  }
  for code in 0..<512 {
    if @x86.packed_kind(code) is Some((kind, w)) {
      for s in [x1, mem] {
        c.add(PackedOp(kind, d, s), w)
      }
      if code >= 0x60 && code < 256 {
        for s in [mm1, mem] {
          c.add(Mmx(mm0, s, Some(kind)), w)
        }
      }
      for both in [false, true] {
        for s in [x2, mem] {
          c.add(Vex(Integer(kind), x0, l, s, both), w)
        }
      }
    }
  }
  for both in [false, true] {
    for aligned in [false, true] {
      for (dst, src) in [(x0, x2), (mem, x2), (x0, mem)] {
        c.add(Vex(Copy(aligned), dst, l, src, both), 128)
      }
    }
    for s in [x2, mem] {
      c.add(Vex(SwizzleBytes, x0, l, s, both), 8)
      c.add(Vex(Rearrange(MAP0, MAP1, MAP2, MAP3), x0, l, s, both), 128)
      for i in 0..<5 {
        for w in [32, 64] {
          c.add(Vex(Arithmetic(@handler.floats[i]), x0, l, s, both), w)
        }
      }
    }
  }
}
