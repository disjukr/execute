// SPDX-License-Identifier: MIT

///|
test "x87 exact copies preserve both words and exception metadata" {
  fn check(
    src : Int32,
    dst : Int32,
    x : UInt64,
    h : UInt64,
    cw : UInt64,
  ) -> Unit raise {
    let desc = code(COPY, src, src, dst)
    let (bits, meta) = apply(desc, x, h, x, h, cw)
    let { lo: ref_bits, hi: ref_meta, } = precise(desc, x, h, x, h, cw)
    assert_eq(bits, ref_bits)
    assert_eq(meta, ref_meta)
    if dst == EXT && (src == F32 || src == F64) {
      let out = code(COPY, EXT, EXT, src)
      let (back, flags) = apply(out, bits, meta & 65535UL, 0UL, 0UL, cw)
      let { lo: ref_back, hi: ref_flags, } = precise(
        out,
        bits,
        meta & 65535UL,
        0UL,
        0UL,
        cw,
      )
      assert_eq(back, ref_back)
      assert_eq(flags, ref_flags)
    }
  }
  let words : Array[UInt64] = [
    0UL,
    1UL,
    0x7fffUL,
    0x8000UL,
    0xffffUL,
    0x007fffffUL,
    0x00800000UL,
    0x7f7fffffUL,
    0x7f800000UL,
    0x7f800001UL,
    0x80000000UL,
    0xffffffffUL,
    0x000fffffffffffffUL,
    0x0010000000000000UL,
    0x7fefffffffffffffUL,
    0x7ff0000000000000UL,
    0x7ff0000000000001UL,
    TOP,
    TOP + 1UL,
    0x8000010000000000UL,
    0xc000000000000000UL,
    0xffffffffffffffffUL,
  ]
  let mut seed = 0x37e5b94c0d22a65bUL
  for i in 0..<16 {
    let cw = ((i << 8) | (if i % 2 == 0 { 0 } else { 63 })).to_uint64()
    for bits in words {
      for sign in [0UL, 32768UL] {
        for src in [I16, I32, I64, F32, F64] {
          check(src, EXT, bits | (sign << (integer_bits(src) - 16)), 0UL, cw)
          check(src, EXT, bits | (sign << 48), 0UL, cw)
        }
        for
          exp in [
            0, 1, 15360, 15361, 16256, 16257, 16383, 16510, 16511, 17406, 17407,
            32766, 32767,
          ] {
          for out in [F32, F64] {
            check(EXT, out, bits, sign | exp.to_uint64(), cw)
          }
        }
      }
    }
    for _ in 0..<512 {
      seed = seed * 6364136223846793005UL + 1442695040888963407UL
      for src in [I16, I32, I64, F32, F64] {
        check(src, EXT, seed, 0UL, cw)
      }
      for out in [F32, F64] {
        check(EXT, out, seed, seed >> 27, cw)
      }
    }
  }
}
