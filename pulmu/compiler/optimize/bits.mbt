// SPDX-License-Identifier: MIT

///|
/// A bit is definitely set in must, possibly set in may. These are
/// also unsigned lower and upper bounds, including after wrapping
/// arithmetic. In particular a relocated PC is never a constant.
pub(all) struct Bits {
  must : UInt64
  may : UInt64
}

///|
pub let any_bits : Bits = { must: 0UL, may: 0xffffffffffffffffUL, }

///|
let flag_bits : Bits = { must: 0UL, may: 1UL, }

///|
fn exact(x : UInt64) -> Bits {
  { must: x, may: x, }
}

///|
fn Values::bits(self : Values, id : Int32) -> Bits {
  if id < @ir.SLOTS {
    self.inputs[id]
  } else {
    self.facts[id - @ir.SLOTS]
  }
}

///|
/// Compare the carries produced with all unknown operand bits clear
/// and all set. Carry into each bit is monotone in both low parts.
/// Even with 64-bit wrap a fixed bit that agrees in both sums is known.
fn Bits::sum(a : Bits, b : Bits, carry : UInt64) -> Bits {
  let low = a.must + b.must + carry
  let high = a.may + b.may + carry
  let unknown = (a.may ^ a.must) | (b.may ^ b.must) | (low ^ high)
  { must: low & unknown.lnot(), may: low | unknown, }
}

///|
fn Bits::binary(a : Bits, op : @ir.Binary, b : Bits) -> Bits {
  match op {
    And => { must: a.must & b.must, may: a.may & b.may, }
    Or => { must: a.must | b.must, may: a.may | b.may, }
    Xor =>
      {
        must: (a.must & b.may.lnot()) | (b.must & a.may.lnot()),
        may: (a.may & b.must.lnot()) | (b.may & a.must.lnot()),
      }
    Eq =>
      if (a.must & b.may.lnot()) != 0UL || (b.must & a.may.lnot()) != 0UL {
        exact(0UL)
      } else {
        flag_bits
      }
    Lt =>
      if a.may < b.must {
        exact(1UL)
      } else if a.must >= b.may {
        exact(0UL)
      } else {
        flag_bits
      }
    Add => a.sum(b, 0UL)
    Sub => a.sum({ must: b.may.lnot(), may: b.must.lnot(), }, 1UL)
    Shl | Shr | Sar =>
      if (b.must & 63UL) == (b.may & 63UL) {
        let amount = b.must & 63UL
        {
          must: @ir.eval(op, a.must, amount),
          may: @ir.eval(op, a.may, amount),
        }
      } else {
        any_bits
      }
    Mul => {
      // Multiples remain aligned even when the product wraps.
      let zeros = a.may.ctz() + b.may.ctz()
      if zeros >= 64 {
        exact(0UL)
      } else {
        { must: 0UL, may: any_bits.may << zeros, }
      }
    }
  }
}

///|
fn Values::infer(self : Values, node : @ir.Node) -> Bits {
  match node {
    Literal(n) => exact(n)
    Bin(op, a, b) => self.bits(a).binary(op, self.bits(b))
    Select(_, yes, no) => {
      let a = self.bits(yes)
      let b = self.bits(no)
      { must: a.must & b.must, may: a.may | b.may, }
    }
    Bit(a, pos) => {
      let bits = self.bits(a)
      { must: (bits.must >> pos) & 1UL, may: (bits.may >> pos) & 1UL, }
    }
    EvenParity(_) | Auxiliary(_, _, _) | Overflow(_, _, _, _, _) => flag_bits
    Borrow(a, b, c) => {
      let x = self.bits(a)
      let y = self.bits(b)
      let cin = self.bits(c)
      {
        must: @flags.borrow(x.may, y.must, cin.must != 0UL).to_uint64(),
        may: @flags.borrow(x.must, y.may, cin.may != 0UL).to_uint64(),
      }
    }
    Carry(a, b, mask, c) => {
      let x = self.bits(a)
      let y = self.bits(b)
      let cin = self.bits(c)
      if x.may > mask || y.may > mask {
        return flag_bits
      }
      {
        must: @flags.carry(x.must, y.must, mask, cin.must != 0UL).to_uint64(),
        may: @flags.carry(x.may, y.may, mask, cin.may != 0UL).to_uint64(),
      }
    }
    Count(_, _) => { must: 0UL, may: 127UL, }
    Load(_, _, width) if width < 8 => { must: 0UL, may: @ir.mask(width * 8), }
    MoveMask(w, _, _) => { must: 0UL, may: @ir.mask(128 / w), }
    SignExtend(a, w) => {
      let x = self.bits(a)
      { must: @ir.sign_extend(x.must, w), may: @ir.sign_extend(x.may, w), }
    }
    ByteSwap(id, w) => {
      let b = self.bits(id)
      { must: @ir.swap(b.must, w), may: @ir.swap(b.may, w), }
    }
    _ => any_bits
  }
}
