// SPDX-License-Identifier: MIT

///|
/// Unsigned 128 by 64. The caller checked hi < divisor before this
/// operation, so a single 64-bit word holds the quotient.
pub fn quotient(hi : UInt64, lo : UInt64, divisor : UInt64) -> UInt64 {
  if hi == 0UL {
    return lo / divisor
  }
  let mut r = hi
  let mut q = lo
  for _ in 0..<64 {
    let carry = r >> 63
    r = (r << 1) | (q >> 63)
    q = q << 1
    if carry != 0UL || r >= divisor {
      r = r - divisor
      q = q | 1UL
    }
  }
  q
}

///|
/// Work with unsigned magnitudes even for the most negative signed
/// dividend. Test the signed result against its asymmetric limits before
/// publishing either register. IDIV truncates toward zero.
fn Step::divide(s : Step, src : @x86.Operand, w : Int32, signed : Bool) -> Unit {
  let zero = s.lit(0UL)
  let one = s.lit(1UL)
  let d = s.read(src, w)
  let high : @x86.Operand = if w == 8 { High(0) } else { Reg(2) }
  let hi = s.read(high, w)
  let lo = s.read(Reg(0), w)
  fn negate(x : Int32) -> Int32 {
    s.trim(s.bin(Sub, zero, x), w)
  }
  let mut h = hi
  let mut l = lo
  let mut divisor = d
  let mut negative = zero
  let mut negative_q = zero
  if signed {
    negative = s.bit(hi, w - 1)
    let negative_d = s.bit(d, w - 1)
    negative_q = s.bin(Xor, negative, negative_d)
    let neg_hi = s.trim(
      s.bin(Sub, s.bin(Sub, zero, hi), s.bin(Lt, zero, lo)),
      w,
    )
    h = s.node(Select(negative, neg_hi, hi))
    l = s.node(Select(negative, negate(lo), lo))
    divisor = s.node(Select(negative_d, negate(d), d))
  }
  // This comparison catches a zero divisor and every unsigned overflow.
  ignore(s.node(TrapIf(s.bin(Xor, s.bin(Lt, h, divisor), one), 17)))
  let q = if w == 64 {
    s.node(Quotient(h, l, divisor))
  } else {
    let n = s.bin(Or, l, s.bin(Shl, h, s.lit(w.to_uint64())))
    s.node(Quotient(zero, n, divisor))
  }
  let rem = s.trim(s.bin(Sub, l, s.bin(Mul, q, divisor)), w)
  if signed {
    let limit = s.bin(Add, s.lit(mask(w - 1)), negative_q)
    ignore(s.node(TrapIf(s.bin(Lt, limit, q), 17)))
    s.write(Reg(0), s.node(Select(negative_q, negate(q), q)), w)
    s.write(high, s.node(Select(negative, negate(rem), rem)), w)
  } else {
    s.write(Reg(0), q, w)
    s.write(high, rem, w)
  }
}
