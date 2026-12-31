// SPDX-License-Identifier: MIT

///|
fn greater_magnitude(x : Value, y : Value) -> Bool {
  x.exp > y.exp || (x.exp == y.exp && x.sig > y.sig)
}

///|
fn add(f : Format, a : Value, b : Value) -> Evaluated {
  let (x, y) = if greater_magnitude(b, a) { (b, a) } else { (a, b) }
  if x.exp == SPECIAL {
    if y.exp == SPECIAL && x.neg != y.neg {
      return Evaluated::new(indefinite(), INVALID)
    }
    return Evaluated::new(x, 0)
  }
  if x.neg != y.neg && x.exp == y.exp && x.sig == y.sig {
    return Evaluated::new(zero(f.mode == 1), 0)
  }
  if y.exp == ZERO {
    return convert(f, x)
  }
  let { hi, lo, } = shift(y.sig, 0UL, x.exp - y.exp)
  if x.neg == y.neg {
    let sum = x.sig + hi
    if sum < x.sig {
      let { hi: h, lo: l, } = shift(sum, lo, 1)
      return rounded(f, x.neg, x.exp + 1, h | TOP, l)
    }
    return rounded(f, x.neg, x.exp, sum, lo)
  }
  let top = x.sig - hi - (lo != 0UL).to_uint64()
  let bottom = 0UL - lo
  if top == 0UL {
    let shift = bottom.clz()
    return rounded(f, x.neg, x.exp - 64 - shift, bottom << shift, 0UL)
  }
  let n = top.clz()
  if n == 0 {
    return rounded(f, x.neg, x.exp, top, bottom)
  }
  rounded(f, x.neg, x.exp - n, (top << n) | (bottom >> (64 - n)), bottom << n)
}

///|
/// The two words cross helper boundaries for every series term.
/// Return them directly instead of allocating a tuple per product.
#valtype
priv struct WordPair {
  hi : UInt64
  lo : UInt64
}

///|
fn product(a : UInt64, b : UInt64) -> WordPair {
  let mask = 0xffffffffUL
  let ah = a >> 32
  let bh = b >> 32
  let al = a & mask
  let bl = b & mask
  let x = ah * bl
  let y = al * bh
  let carry = ((al * bl) >> 32) + (x & mask) + (y & mask)
  { hi: ah * bh + (x >> 32) + (y >> 32) + (carry >> 32), lo: a * b, }
}

///|
fn multiply(f : Format, x : Value, y : Value) -> Evaluated {
  let neg = x.neg != y.neg
  if x.exp == SPECIAL || y.exp == SPECIAL {
    if x.exp == ZERO || y.exp == ZERO {
      return Evaluated::new(indefinite(), INVALID)
    }
    return Evaluated::new(infinity(neg), 0)
  }
  if x.exp == ZERO || y.exp == ZERO {
    return Evaluated::new(zero(neg), 0)
  }
  let { hi: h, lo: l, } = product(x.sig, y.sig)
  if h >= TOP {
    rounded(f, neg, x.exp + y.exp + 1, h, l)
  } else {
    rounded(f, neg, x.exp + y.exp, (h << 1) | (l >> 63), l << 1)
  }
}
