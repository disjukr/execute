// SPDX-License-Identifier: MIT

///|
fn Step::signed_lane(s : Step, value : Int32, w : Int32) -> Int32 {
  let sign = s.lit(1UL << (w - 1))
  s.bin(Sub, s.bin(Xor, value, sign), sign)
}

///|
fn Step::saturate_word(s : Step, value : Int32) -> Int32 {
  let outside = s.bin(Lt, s.lit(65535UL), s.bin(Add, value, s.lit(32768UL)))
  let limit = s.node(Select(s.bit(value, 63), s.lit(32768UL), s.lit(32767UL)))
  s.node(Select(outside, limit, value))
}

///|
fn Step::distance(s : Step, x : Int32, y : Int32) -> Int32 {
  s.node(Select(s.bin(Lt, x, y), s.bin(Sub, y, x), s.bin(Sub, x, y)))
}

///|
/// SSSE3 and PSADBW use the same lane semantics for MMX and XMM.
/// Horizontal operations read the whole first input before the second.
fn Step::supplemental(
  s : Step,
  op : Int32,
  dst : @x86.Operand,
  src : @x86.Operand,
  w : Int32,
) -> Unit {
  let xmm = dst is Xmm(_)
  let (a, ah, b, bh) = if dst is Xmm(r) {
    let (lo, hi) = s.read_vector(src, true)
    (XMM + 2 * r, XMM + 2 * r + 1, lo, hi)
  } else {
    s.enter_mmx()
    let x = s.read(dst, 64)
    let y = s.read(src, 64)
    (x, x, y, y)
  }
  let z = s.lit(0UL)
  let count = (if xmm { 128 } else { 64 }) / w
  fn lane(i : Int32) -> Int32 {
    if op == 0xf6 {
      let mut sum = z
      for j in 0..<8 {
        let k = 8 * i + j
        sum = s.bin(
          Add,
          sum,
          s.distance(s.element(a, ah, 8, k), s.element(b, bh, 8, k)),
        )
      }
      return sum
    }
    if op == 4 {
      fn product(i : Int32) -> Int32 {
        s.bin(
          Mul,
          s.element(a, ah, 8, i),
          s.signed_lane(s.element(b, bh, 8, i), 8),
        )
      }
      return s.saturate_word(s.bin(Add, product(2 * i), product(2 * i + 1)))
    }
    if op < 8 {
      let (lo, hi, j) = if i < count / 2 {
        (a, ah, i * 2)
      } else {
        (b, bh, i * 2 - count)
      }
      let x = s.element(lo, hi, w, j)
      let y = s.element(lo, hi, w, j + 1)
      let kind : Binary = if op < 4 { Add } else { Sub }
      return if op == 3 || op == 7 {
        s.saturate_word(s.bin(kind, s.signed_lane(x, w), s.signed_lane(y, w)))
      } else {
        s.bin(kind, x, y)
      }
    }
    let y = s.element(b, bh, w, i)
    if op >= 0x1c {
      return s.node(Select(s.bit(y, w - 1), s.bin(Sub, z, y), y))
    }
    let x = s.element(a, ah, w, i)
    if op == 0x0b {
      // The high rounded multiply wraps -32768 * -32768 to 0x8000.
      let product = s.bin(Mul, s.signed_lane(x, w), s.signed_lane(y, w))
      return s.bin(Sar, s.bin(Add, product, s.lit(16384UL)), s.lit(15UL))
    }
    s.node(Select(y, s.node(Select(s.bit(y, w - 1), s.bin(Sub, z, x), x)), z))
  }
  if dst is Xmm(r) {
    s.assemble(r, w, lane)
  } else {
    s.write(dst, s.assemble_half(w, 0, lane), 64)
  }
}

///|
fn Step::multiple_sad(
  s : Step,
  dst : Int32,
  src : @x86.Operand,
  control : Int32,
) -> Unit {
  let a = XMM + 2 * dst
  let (b, bh) = s.read_vector(src, true)
  let start = control & 4
  let pattern = 4 * (control & 3)
  s.assemble(dst, 16, i => {
    let mut sum = s.lit(0UL)
    for j in 0..<4 {
      let u = s.element(a, a + 1, 8, start + i + j)
      let v = s.element(b, bh, 8, pattern + j)
      sum = s.bin(Add, sum, s.distance(u, v))
    }
    sum
  })
}
