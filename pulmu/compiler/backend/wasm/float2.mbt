// SPDX-License-Identifier: MIT

///|
/// A binary64 pair remains speculative until both lanes pass. The
/// caller guards rounding and the precision mask. Return an i32
/// indicating that the pair needs exact per-lane evaluation.
fn Code::checked_float2(
  c : Code,
  op : Int32,
  left : () -> Unit,
  right : () -> Unit,
  same : Bool,
  dest : Int32,
) -> Unit {
  fn splat(bits : UInt64) -> Unit {
    c.lit(bits)
    c.raw(b"\xfd\x12")
  }
  fn magnitude() -> Unit {
    c.with_index(0xfd, 0xec) // f64x2.abs
  }
  fn tiny(nonzero : UInt64) -> Unit {
    // Clear the sign after subtracting one. Zero then becomes the
    // largest signed magnitude, outside the rejected interval.
    magnitude()
    splat(1UL)
    c.with_index(0xfd, 0xd1) // i64x2.sub
    magnitude()
    splat(nonzero)
    c.with_index(0xfd, 0xd8) // i64x2.lt_s
  }
  left()
  if op != @fp.SQRT {
    right()
  }
  c.with_index(
    0xfd,
    match op {
      @fp.ADD => 0xf0
      @fp.SUB => 0xf1
      @fp.MUL => 0xf2
      @fp.DIV => 0xf3
      _ => 0xef
    },
  )
  c.tee(dest)
  magnitude()
  splat(0x7fefffffffffffffUL)
  c.with_index(0xfd, 0xd9) // i64x2.gt_s
  // The smallest normal result can have rounded up from below.
  c.get(dest)
  if op == @fp.MUL || op == @fp.DIV {
    magnitude()
    splat(0x0010000000000001UL)
    c.with_index(0xfd, 0xd8)
    // A zero result from nonzero operands can hide underflow.
    left()
    splat(0UL)
    c.raw(b"\xfd\x47")
    if op == @fp.MUL && !same {
      right()
      splat(0UL)
      c.raw(b"\xfd\x47\xfd\x50")
    }
    c.raw(b"\xfd\x4f") // andnot
  } else {
    tiny(0x0010000000000000UL)
  }
  c.raw(b"\xfd\x50")
  left()
  tiny(0x000fffffffffffffUL)
  c.raw(b"\xfd\x50")
  if op != @fp.SQRT && !same {
    right()
    tiny(0x000fffffffffffffUL)
    c.raw(b"\xfd\x50")
  }
  c.raw(b"\xfd\x53")
}

///|
/// Both lanes passed checked_float2. Return a two-bit mask of
/// inexact results. A set sticky bit lets the caller skip this test.
fn Code::inexact_float2(
  c : Code,
  op : Int32,
  left : () -> Unit,
  right : () -> Unit,
  dest : Int32,
) -> Unit {
  if op == @fp.ADD || op == @fp.SUB {
    // Check both inverse sums so the larger addend is subtracted
    // exactly, including when the smaller one disappeared entirely.
    c.get(dest)
    right()
    c.with_index(0xfd, if op == @fp.ADD { 0xf1 } else { 0xf0 })
    left()
    c.raw(b"\xfd\x48")
    if op == @fp.ADD {
      c.get(dest)
      left()
    } else {
      left()
      c.get(dest)
    }
    c.with_index(0xfd, 0xf1)
    right()
    c.raw(b"\xfd\x48\xfd\x50")
    c.with_index(0xfd, 0xc4) // i64x2.bitmask
    return
  }
  fn result() -> Unit {
    c.get(dest)
  }
  // For division and square root the inverse product must match
  // the input AND be exact. It can round back to the original bits.
  let x = if op == @fp.MUL { left } else { result }
  let y = if op == @fp.SQRT { result } else { right }
  let z = if op == @fp.MUL { result } else { left }
  for lane in 0..<2 {
    fn bits(src : () -> Unit) -> Unit {
      src()
      c.raw(b"\xfd\x1d")
      c.op(lane)
    }
    fn exponent(src : () -> Unit) -> Unit {
      bits(src)
      c.raw(b"\x42\x34\x88")
      c.lit(2047UL)
      c.op(0x83)
    }
    // Rearrange the integer exact_product test to compare the
    // lowest occupied bit of x*y with the lowest bit retained in z.
    for src in [x, y] {
      bits(src)
      c.lit(0x0010000000000000UL)
      c.raw(b"\x84\x7a")
      exponent(src)
      c.op(0x7c)
    }
    c.op(0x7c)
    exponent(z)
    c.lit(1075UL)
    c.raw(b"\x7c\x54")
    if op != @fp.MUL {
      bits(x)
      c.op(0xbf)
      bits(y)
      c.raw(b"\xbf\xa2")
      bits(z)
      c.raw(b"\xbf\x62\x72")
    }
    // Zero passed the guard only if it was exact, also for 0 / inf.
    bits(z)
    c.raw(b"\x42\x01\x86\x50\x45\x71")
    if lane == 1 {
      c.raw(b"\x41\x01\x74\x72")
    }
  }
}
