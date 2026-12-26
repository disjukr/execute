// SPDX-License-Identifier: MIT

///|
/// Many moves and immediate shuffles select one intact source word.
/// Preserve its SSA identity, even if the other half needs a shuffle.
fn Step::select_bytes(
  s : Step,
  a : Int32,
  b : Int32,
  c : Int32,
  d : Int32,
  selectors : UInt64,
) -> Int32 {
  match selectors {
    0x0706050403020100UL => a
    0x0f0e0d0c0b0a0908UL => b
    0x1716151413121110UL => c
    0x1f1e1d1c1b1a1918UL => d
    _ => s.node(Shuffle(a, b, c, d, selectors))
  }
}

///|
fn Step::packed_halves(
  s : Step,
  op : @x86.Packed,
  w : Int32,
  dst : Int32,
  left : Int32,
  lo : Int32,
  hi : Int32,
) -> Unit {
  if left == lo && left + 1 == hi {
    match op {
      And | Or | MinU | MinS | MaxU | MaxS | Average => {
        if dst != left {
          s.put(dst, left)
          s.put(dst + 1, left + 1)
        }
        return
      }
      AndNot | Xor | Sub | SubSatU | SubSatS | Greater | Equal => {
        let value = s.lit(if op == Equal { mask(64) } else { 0UL })
        s.put(dst, value)
        s.put(dst + 1, value)
        return
      }
      _ => ()
    }
  }
  s.put(dst, s.node(Lanes(op, w, left, lo)))
  s.put(dst + 1, s.node(Lanes(op, w, left + 1, hi)))
}

///|
fn Step::blend(s : Step, dst : Int32, src : @x86.Operand, w : Int32) -> Unit {
  let (lo, hi) = s.read_vector(src, true)
  let a = XMM + 2 * dst
  s.assemble(dst, w, i => {
    let bit = (i + 1) * w - 1
    let take = s.bit(XMM + bit / 64, bit & 63)
    s.node(Select(take, s.element(lo, hi, w, i), s.element(a, a + 1, w, i)))
  })
}

///|
/// Widening loads read just the active lanes. A short source at the end
/// of a page must not translate the next page.
fn Step::widen(
  s : Step,
  dst : Int32,
  src : @x86.Operand,
  from : Int32,
  w : Int32,
  signed : Bool,
) -> Unit {
  let lo = s.read(src, 128 / w * from)
  let sign = s.lit(1UL << (from - 1))
  s.assemble(dst, w, i => {
    let x = s.element(lo, lo, from, i)
    if signed {
      s.bin(Sub, s.bin(Xor, x, sign), sign)
    } else {
      x
    }
  })
}

///|
fn Step::test_vector(s : Step, dst : Int32, src : @x86.Operand) -> Unit {
  let (lo, hi) = s.read_vector(src, true)
  let a = XMM + 2 * dst
  let z = s.lit(0UL)
  let ones = s.lit(0xffffffffffffffffUL)
  let matching = s.bin(Or, s.bin(And, a, lo), s.bin(And, a + 1, hi))
  let outside = s.bin(
    Or,
    s.bin(And, s.bin(Xor, a, ones), lo),
    s.bin(And, s.bin(Xor, a + 1, ones), hi),
  )
  s.put(ZF, s.bin(Eq, matching, z))
  s.put(CF, s.bin(Eq, outside, z))
  for r in [OF, SF, AF, PF] {
    s.put(r, z)
  }
}

///|
fn Step::min_position(s : Step, dst : Int32, src : @x86.Operand) -> Unit {
  let (lo, hi) = s.read_vector(src, true)
  let mut value = s.trim(lo, 16)
  let mut index = s.lit(0UL)
  for i in 1..<8 {
    let next = s.element(lo, hi, 16, i)
    let take = s.bin(Lt, next, value)
    index = s.node(Select(take, s.lit(i.to_uint64() << 16), index))
    value = s.node(Select(take, next, value))
  }
  s.put(XMM + 2 * dst, s.bin(Or, value, index))
  s.put(XMM + 2 * dst + 1, s.lit(0UL))
}

///|
fn Step::insert_float(
  s : Step,
  dst : Int32,
  src : @x86.Operand,
  mode : Int32,
) -> Unit {
  let a = XMM + dst * 2
  let v = if src is Xmm(r) {
    s.element(XMM + 2 * r, XMM + 2 * r + 1, 32, mode >> 6)
  } else {
    s.read(src, 32)
  }
  s.assemble(dst, 32, i => {
    if (mode & (1 << i)) != 0 {
      s.lit(0UL)
    } else if i == ((mode >> 4) & 3) {
      v
    } else {
      s.element(a, a + 1, 32, i)
    }
  })
}

///|
fn Step::align_right(
  s : Step,
  dst : Int32,
  src : @x86.Operand,
  n : Int32,
) -> Unit {
  let (lo, hi) = s.read_vector(src, true)
  let a = XMM + 2 * dst
  for half in 0..<2 {
    let mut selectors = 0UL
    let mut valid = 0UL
    for i in 0..<8 {
      let lane = n + 8 * half + i
      if lane < 32 {
        selectors = selectors | (lane.to_uint64() << (8 * i))
        valid = valid | (255UL << (8 * i))
      }
    }
    let value = s.select_bytes(lo, hi, a, a + 1, selectors)
    s.put(
      a + half,
      if valid == mask(64) {
        value
      } else {
        s.bin(And, value, s.lit(valid))
      },
    )
  }
}
