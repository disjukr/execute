// SPDX-License-Identifier: MIT

///|
/// Integer assists are pure, share no guest memory and cannot trap. The
/// operands have already passed the normal address and exception checks.
pub fn assist(
  code : Int32,
  a : UInt64,
  ah : UInt64,
  b : UInt64,
  bh : UInt64,
  n : UInt64,
  m : UInt64,
) -> UInt64 {
  if code == OBSERVE_X87 {
    return a
  }
  if code >= 512 {
    let mut crc = a
    let mut data = b
    for _ in 0..<(code - 512) {
      let odd = (crc ^ data) & 1UL
      crc = (crc >> 1) ^ ((0UL - odd) & 0x82f63b78UL)
      data = data >> 1
    }
    return crc
  }
  let width = if (code & 1) == 0 { 8 } else { 16 }
  let size = 128 / width
  let bias = if (code & 2) == 0 { 0UL } else { 1UL << (width - 1) }
  let unit = mask(width)
  fn get(lo : UInt64, hi : UInt64, i : Int32) -> UInt64 {
    let shift = i * width
    let half = if shift < 64 { lo } else { hi }
    ((half >> (shift & 63)) & unit) ^ bias
  }
  fn length(lo : UInt64, hi : UInt64, count : UInt64) -> Int32 {
    if (code & 256) != 0 {
      for i in 0..<size {
        if get(lo, hi, i) == bias {
          return i
        }
      }
    } else {
      // Saturate even the most negative signed count, without signed negation.
      let mag = if count >> 63 == 0UL { count } else { 0UL - count }
      if mag < size.to_uint64() {
        return mag.to_int()
      }
    }
    size
  }
  let x = length(a, ah, n)
  let y = length(b, bh, m)
  fn matches(j : Int32) -> Bool {
    let v = get(b, bh, j)
    match (code >> 2) & 3 {
      0 => {
        if j >= y {
          return false
        }
        for i in 0..<x {
          if v == get(a, ah, i) {
            return true
          }
        }
        false
      }
      1 => {
        if j >= y {
          return false
        }
        for i = 0; i + 1 < x; i = i + 2 {
          if get(a, ah, i) <= v && v <= get(a, ah, i + 1) {
            return true
          }
        }
        false
      }
      2 => if j >= x || j >= y { j >= x && j >= y } else { v == get(a, ah, j) }
      _ => {
        // Ordered comparisons stop at the physical end of the operand.
        for i = 0; i < x && j + i < size; i = i + 1 {
          if j + i >= y || get(a, ah, i) != get(b, bh, j + i) {
            return false
          }
        }
        true
      }
    }
  }
  let mut result = 0UL
  for j in 0..<size {
    let invert = (code & 16) != 0 && ((code & 32) == 0 || j < y)
    if matches(j) != invert {
      result = result | (1UL << j)
    }
  }
  let index = if result == 0UL {
    size
  } else if (code & 64) == 0 {
    result.ctz()
  } else {
    63 - result.clz()
  }
  result |
  ((x < size).to_uint64() << 16) |
  ((y < size).to_uint64() << 17) |
  (index.to_uint64() << 24)
}

///|
fn Step::compare_text(
  s : Step,
  a : Int32,
  src : @x86.Operand,
  code : Int32,
  w : Int32,
) -> Unit {
  let z = s.lit(0UL)
  let lo = XMM + 2 * a
  let (b, bh) = s.read_vector(src, false)
  fn length(r : Int32) -> Int32 {
    if (code & 256) != 0 {
      z
    } else if w == 64 {
      r
    } else {
      s.node(SignExtend(r, 32))
    }
  }
  let packed = s.node(Assist(code, lo, lo + 1, b, bh, length(0), length(2)))
  let bits = s.trim(packed, 16)
  s.put(SF, s.bit(packed, 16))
  s.put(ZF, s.bit(packed, 17))
  s.put(OF, s.bit(bits, 0))
  s.put(CF, s.bin(Lt, z, bits))
  s.put(PF, z)
  s.put(AF, z)
  if (code & 128) != 0 {
    s.put(1, s.bin(Shr, packed, s.lit(24UL)))
  } else if (code & 64) == 0 {
    s.put(XMM, bits)
    s.put(XMM + 1, z)
  } else {
    let width = 8 << (code & 1)
    let count = 64 / width
    for half in 0..<2 {
      let mut expanded = z
      for i in 0..<count {
        let unit = s.lit(mask(width) << (i * width))
        expanded = s.bin(
          Or,
          expanded,
          s.node(Select(s.bit(bits, half * count + i), unit, z)),
        )
      }
      s.put(XMM + half, expanded)
    }
  }
}
