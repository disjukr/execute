// SPDX-License-Identifier: MIT

///|
pub fn shuffle(
  a : UInt64,
  b : UInt64,
  c : UInt64,
  d : UInt64,
  m : UInt64,
) -> UInt64 {
  let mut result = 0UL
  for i in 0..<8 {
    let idx = ((m >> (8 * i)) & 31UL).to_int()
    let word = match idx >> 3 {
      0 => a
      1 => b
      2 => c
      _ => d
    }
    result = result | (((word >> (8 * (idx & 7))) & 255UL) << (i * 8))
  }
  result
}

///|
pub fn swizzle(a : UInt64, ah : UInt64, indices : UInt64) -> UInt64 {
  let mut result = 0UL
  for i in 0..<8 {
    let j = (indices >> (8 * i)).to_int() & 0x8f
    if j < 16 {
      let half = if j < 8 { a } else { ah }
      result = result | (((half >> (8 * (j & 7))) & 255UL) << (8 * i))
    }
  }
  result
}

///|
pub fn move_mask(w : Int32, a : UInt64, b : UInt64) -> UInt64 {
  let mut result = 0UL
  for i in 0..<(128 / w) {
    let word = if i * w < 64 { a } else { b }
    result = result | (((word >> (((i + 1) * w - 1) & 63)) & 1UL) << i)
  }
  result
}

///|
pub fn packed_shift(
  kind : @x86.ShiftKind,
  w : Int32,
  x : UInt64,
  n : UInt64,
) -> UInt64 {
  let mut result = 0UL
  for off = 0; off < 64; off = off + w {
    let lane = (x >> off) & mask(w)
    let value = match kind {
      Left => lane << n.to_int()
      Arithmetic =>
        ((lane << (64 - w)).reinterpret_as_int64() >> (64 - w + n.to_int())).reinterpret_as_uint64()
      _ => lane >> n.to_int()
    }
    result = result | ((value & mask(w)) << off)
  }
  result
}
