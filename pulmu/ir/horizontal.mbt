// SPDX-License-Identifier: MIT

///|
fn Step::element(
  s : Step,
  lo : Int32,
  hi : Int32,
  w : Int32,
  i : Int32,
) -> Int32 {
  let shift = w * i
  let half = if shift < 64 { lo } else { hi }
  let value = if (shift & 63) == 0 {
    half
  } else {
    s.bin(Shr, half, s.lit((shift & 63).to_uint64()))
  }
  s.trim(value, w)
}

///|
/// Build the vector entirely from inputs before exposing either half.
fn Step::assemble(
  s : Step,
  dst : Int32,
  w : Int32,
  lane : (Int32) -> Int32,
) -> Unit {
  for k in 0..<2 {
    s.put(XMM + dst * 2 + k, s.assemble_half(w, k, lane))
  }
}

///|
fn Step::assemble_half(
  s : Step,
  w : Int32,
  k : Int32,
  lane : (Int32) -> Int32,
) -> Int32 {
  let count = 64 / w
  let mut value = s.trim(lane(k * count), w)
  for i in 1..<count {
    let shifted = s.bin(
      Shl,
      s.trim(lane(k * count + i), w),
      s.lit((w * i).to_uint64()),
    )
    value = s.bin(Or, value, shifted)
  }
  value
}

///|
/// Dot product masks the multiplications first, then sums adjacent pairs
/// in the architectural order. Disabled output lanes receive positive zero.
fn Step::dot(
  s : Step,
  dst : Int32,
  src : @x86.Operand,
  keep : Int32,
  w : Int32,
) -> Unit {
  let (b, bh) = s.read_vector(src, true)
  let a = XMM + 2 * dst
  let zero = s.lit(0UL)
  fn product(i : Int32) -> Int32 {
    if (keep & (16 << i)) == 0 {
      return zero
    }
    s.float_lane(FMul, w, s.element(a, a + 1, w, i), s.element(b, bh, w, i))
  }
  let low = s.float_lane(FAdd, w, product(0), product(1))
  let result = if w == 64 {
    low
  } else {
    let high = s.float_lane(FAdd, w, product(2), product(3))
    s.float_lane(FAdd, w, low, high)
  }
  s.assemble(dst, w, i => if (keep & (1 << i)) != 0 { result } else { zero })
}

///|
fn Step::horizontal_float(
  s : Step,
  dst : Int32,
  src : @x86.Operand,
  op : Int32,
  w : Int32,
) -> Unit {
  let (b, bh) = s.read_vector(src, true)
  let a = XMM + 2 * dst
  s.assemble(dst, w, i => {
    if op == 0xd0 {
      s.float_lane(
        if (i & 1) == 0 {
          FSub
        } else {
          FAdd
        },
        w,
        s.element(a, a + 1, w, i),
        s.element(b, bh, w, i),
      )
    } else {
      let (lo, hi) = if i < 64 / w { (a, a + 1) } else { (b, bh) }
      let j = i % (64 / w) * 2
      s.float_lane(
        if op == 0x7c {
          FAdd
        } else {
          FSub
        },
        w,
        s.element(lo, hi, w, j),
        s.element(lo, hi, w, j + 1),
      )
    }
  })
}

///|
fn Step::round_float(
  s : Step,
  dst : Int32,
  src : @x86.Operand,
  mode : Int32,
  w : Int32,
  scalar : Bool,
) -> Unit {
  let f = if w == 32 { @fp.F32 } else { @fp.F64 }
  let code = @fp.code(@fp.ROUND, f, f, f, sse=true) | (mode << 15)
  if scalar {
    let x = s.read(src, w)
    s.put_scalar(XMM + 2 * dst, s.sse(code, x, x), w)
  } else {
    let (lo, hi) = s.read_vector(src, true)
    s.assemble(dst, w, i => {
      let x = s.element(lo, hi, w, i)
      s.sse(code, x, x)
    })
  }
}
