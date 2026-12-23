// SPDX-License-Identifier: MIT

///|
/// The middle limb is a sum of three 32-bit values. Its carry is
/// recovered before adding the high limbs, without a 128-bit host type.
fn Step::unsigned_high(
  self : Step,
  x : Int32,
  y : Int32,
  low : Int32,
  w : Int32,
) -> Int32 {
  if w < 64 {
    return self.trim(self.bin(Shr, low, self.lit(w.to_uint64())), w)
  }
  let n = self.lit(32UL)
  let xl = self.trim(x, 32)
  let yl = self.trim(y, 32)
  let xh = self.bin(Shr, x, n)
  let yh = self.bin(Shr, y, n)
  let cross1 = self.bin(Mul, xh, yl)
  let cross2 = self.bin(Mul, xl, yh)
  let middle = self.bin(
    Add,
    self.bin(Shr, self.bin(Mul, xl, yl), n),
    self.bin(Add, self.trim(cross1, 32), self.trim(cross2, 32)),
  )
  let high = self.bin(Add, self.bin(Shr, cross1, n), self.bin(Shr, cross2, n))
  self.bin(
    Add,
    self.bin(Mul, xh, yh),
    self.bin(Add, high, self.bin(Shr, middle, n)),
  )
}

///|
fn Step::multiply(
  self : Step,
  dst : @x86.Operand?,
  a : @x86.Operand,
  b : @x86.Operand,
  w : Int32,
  signed : Bool,
) -> Unit {
  let x = self.read(a, w)
  let y = self.read(b, w)
  let product = self.bin(Mul, x, y)
  let low = self.trim(product, w)
  let zero = self.lit(0UL)
  let mut high = self.unsigned_high(x, y, product, w)
  let mut expected = zero
  if signed {
    let left = self.node(Select(self.bit(x, w - 1), y, zero))
    let right = self.node(Select(self.bit(y, w - 1), x, zero))
    high = self.trim(self.bin(Sub, self.bin(Sub, high, left), right), w)
    expected = self.node(Select(self.bit(low, w - 1), self.lit(mask(w)), zero))
  }
  let overflow = self.bin(Eq, self.bin(Eq, high, expected), zero)
  self.put(CF, overflow)
  self.put(OF, overflow)
  if dst is Some(target) {
    self.write(target, low, w)
  } else {
    self.write(Reg(0), low, w)
    self.write(if w == 8 { High(0) } else { Reg(2) }, high, w)
  }
}
