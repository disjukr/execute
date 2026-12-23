// SPDX-License-Identifier: MIT

///|
/// Evaluate a half of an XMM value. No lane crosses the 64-bit split.
pub fn lanes(op : @x86.Packed, w : Int32, a : UInt64, b : UInt64) -> UInt64 {
  let m = mask(w)
  let sign = 1UL << (w - 1)
  let mut result = 0UL
  for i = 0; i < 64; i = i + w {
    let x = (a >> i) & m
    let y = (b >> i) & m
    let gt = (x ^ sign) > (y ^ sign)
    let value = match op {
      And => x & y
      AndNot => x.lnot() & y
      Or => x | y
      Xor => x ^ y
      Add => x + y
      Sub => x - y
      Mul => x * y
      MulEvenU => (x & 0xffffffffUL) * (y & 0xffffffffUL)
      MulEvenS => {
        fn sext(v : UInt64) -> UInt64 {
          ((v & 0xffffffffUL) ^ 0x80000000UL) - 0x80000000UL
        }
        sext(x) * sext(y)
      }
      MulHighU => (x * y) >> 16
      MulHighS => (((x ^ sign) - sign) * ((y ^ sign) - sign)) >> 16
      MultiplyAdd => {
        fn signed(v : UInt64) -> UInt64 {
          ((v & 65535UL) ^ 32768UL) - 32768UL
        }
        signed(x) * signed(y) + signed(x >> 16) * signed(y >> 16)
      }
      Equal => if x == y { m } else { 0UL }
      Greater => if gt { m } else { 0UL }
      MinU => if x < y { x } else { y }
      MaxU => if x > y { x } else { y }
      MinS => if gt { y } else { x }
      MaxS => if gt { x } else { y }
      Average => (x + y + 1UL) >> 1
      AddSatU => if x + y > m { m } else { x + y }
      SubSatU => if x < y { 0UL } else { x - y }
      AddSatS | SubSatS => {
        let sum = if op == AddSatS { x + y } else { x - y }
        let overflow = (x ^ sum) &
          (if op == AddSatS { (x ^ y).lnot() } else { x ^ y }) &
          sign
        if overflow == 0UL {
          sum
        } else if (x & sign) == 0UL {
          sign - 1UL
        } else {
          sign
        }
      }
    }
    result = result | ((value & m) << i)
  }
  result
}

///|
fn Step::scalar_move(
  self : Step,
  dst : @x86.Operand,
  src : @x86.Operand,
  w : Int32,
  clear : Bool,
) -> Unit {
  let value = self.read(src, w)
  if !clear && dst is Xmm(i) && src is Xmm(_) {
    let slot = XMM + 2 * i
    let low = if w == 64 {
      value
    } else {
      self.bin(Or, self.bin(And, slot, self.lit(mask(w).lnot())), value)
    }
    self.put(slot, low)
  } else {
    self.write(dst, value, w)
  }
}

///|
/// PACKUS also treats the wider source as signed.
pub fn narrow(w : Int32, signed : Bool, a : UInt64, b : UInt64) -> UInt64 {
  let bits = if signed { w - 1 } else { w }
  let max = mask(bits).reinterpret_as_int64()
  let min = if signed { -max - 1L } else { 0L }
  let mut result = 0UL
  for i in 0..<(64 / w) {
    let src = if i * w < 32 { a } else { b }
    let shift = 64 - 2 * w
    let n = (src << (shift - ((i * w * 2) & 63))).reinterpret_as_int64() >>
      shift
    let clamped = if n < min { min } else if n > max { max } else { n }
    result = result | ((clamped.reinterpret_as_uint64() & mask(w)) << (i * w))
  }
  result
}
