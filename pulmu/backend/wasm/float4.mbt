// SPDX-License-Identifier: MIT

///|
fn Code::splat32(self : Code, word : UInt64) -> Unit {
  self.lit(word)
  self.raw(b"\xa7\xfd\x11")
}

///|
/// abs(x)-1 < 0x007fffff (unsigned) accepts both signs of zero
/// by wrapping them past the top of the subnormal range.
fn Code::subnormal_lanes(self : Code, lo : Int32, hi : Int32) -> Unit {
  self.vector(lo, hi)
  self.with_index(0xfd, 0xe0) // f32x4.abs
  self.splat32(1UL)
  self.with_index(0xfd, 0xb1) // i32x4.sub
  self.splat32(0x007fffffUL)
  self.raw(b"\xfd\x3a") // i32x4.lt_u
}

///|
fn Code::zero_lanes(self : Code) -> Unit {
  self.splat32(0UL)
  self.raw(b"\xfd\x41") // f32x4.eq
}

///|
/// Compute all lanes with standard SIMD when x86 round-to-nearest-even
/// agrees and precision is already sticky and masked. Results at or below
/// the smallest normal, infinities and NaNs go through the full evaluator.
/// A zero result can be exact, or an underflow hidden by rounding.
fn Code::float4(
  self : Code,
  op : Int32,
  a : Int32,
  ah : Int32,
  b : Int32,
  bh : Int32,
  ctrl : Int32,
) -> Unit {
  self.raw(b"\x02\x7e") // block (result i64)
  self.value(ctrl)
  self.lit(0x7020UL)
  self.op(0x83)
  self.lit(0x1020UL)
  self.raw(b"\x51\x04\x40")
  self.vector(a, ah)
  if op != @fp.SQRT {
    self.vector(b, bh)
  }
  self.with_index(
    0xfd,
    match op {
      @fp.ADD => 0xe4
      @fp.SUB => 0xe5
      @fp.MUL => 0xe6
      @fp.DIV => 0xe7
      _ => 0xe3
    },
  )
  self.tee(VECTOR)
  // One unsigned range test identifies all non-normal results and
  // the rounding boundary just above the largest subnormal.
  self.with_index(0xfd, 0xe0)
  self.splat32(0x00800001UL)
  self.with_index(0xfd, 0xb1)
  self.splat32(0x7efffffeUL)
  self.raw(b"\xfd\x3c")
  self.get(VECTOR)
  self.zero_lanes()
  if op == @fp.MUL || op == @fp.DIV {
    self.vector(a, ah)
    self.zero_lanes()
    if op == @fp.MUL {
      self.vector(b, bh)
      self.zero_lanes()
      self.raw(b"\xfd\x50")
    }
    self.raw(b"\xfd\x4e")
  }
  self.raw(b"\xfd\x4f") // unsafe results & ~exact zero
  self.subnormal_lanes(a, ah)
  self.raw(b"\xfd\x50")
  if op != @fp.SQRT && (a != b || ah != bh) {
    self.subnormal_lanes(b, bh)
    self.raw(b"\xfd\x50")
  }
  self.raw(b"\xfd\x53\x45\x04\x40\x42\x00\x0c\x02\x0b\x0b")
  // Recover all four values and their exception bits with the same
  // scalar helper as ADDSS etc. No XMM half has been committed yet.
  self.fp = true
  let desc = @fp.code(op, @fp.F32, @fp.F32, @fp.F32, sse=true)
  for lane in 0..<4 {
    self.lit(desc.lnot().to_uint64())
    self.op(0xa7)
    for id in (if lane < 2 { [a, b] } else { [ah, bh] }) {
      self.value(id)
      if (lane & 1) != 0 {
        self.lit(32UL)
        self.op(0x88)
      }
      self.lit(0UL)
    }
    self.value(ctrl)
    self.with_index(0x10, if self.paged { 1 } else { 0 })
    self.tee(FP_PACKED)
    self.op(0xa7)
    if lane == 0 {
      self.raw(b"\xfd\x11")
    } else {
      self.raw(b"\xfd\x1c")
      self.op(lane)
    }
    self.get(FP_PACKED)
    self.lit(48UL)
    self.op(0x88)
    if lane != 0 {
      self.get(FP_STATUS)
      self.op(0x84)
    }
    self.set(FP_STATUS)
  }
  self.set(VECTOR)
  self.get(FP_STATUS)
  self.op(0x0b)
}
