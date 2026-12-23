// SPDX-License-Identifier: MIT

///|
fn Code::vector(self : Code, lo : Int32, hi : Int32) -> Unit {
  self.simd = true
  self.value(lo)
  self.raw(b"\xfd\x12")
  if lo != hi {
    self.value(hi)
    self.raw(b"\xfd\x1e\x01")
  }
}

///|
fn Code::packed(
  self : Code,
  op : @x86.Packed,
  width : Int32,
  a : Int32,
  ah : Int32,
  b : Int32,
  bh : Int32,
) -> Unit {
  // x86 ANDN complements the left-hand side, Wasm the right.
  if op == AndNot {
    self.vector(b, bh)
    self.vector(a, ah)
  } else {
    self.vector(a, ah)
    self.vector(b, bh)
  }
  self.with_index(
    0xfd,
    match op {
      And => 78
      AndNot => 79
      Or => 80
      Xor => 81
      Add =>
        match width {
          8 => 110
          16 => 142
          32 => 174
          _ => 206
        }
      Sub =>
        match width {
          8 => 113
          16 => 145
          32 => 177
          _ => 209
        }
      Mul =>
        match width {
          16 => 149
          _ => 181
        }
      Equal =>
        match width {
          8 => 35
          16 => 45
          32 => 55
          _ => 214
        }
      Greater =>
        match width {
          8 => 39
          16 => 49
          32 => 59
          _ => 217
        }
      MinU => 119
      MaxU => 121
      MinS => 150
      MaxS => 152
      Average =>
        match width {
          8 => 123
          _ => 155
        }
      AddSatU =>
        match width {
          8 => 112
          _ => 144
        }
      SubSatU =>
        match width {
          8 => 115
          _ => 147
        }
      AddSatS =>
        match width {
          8 => 111
          _ => 143
        }
      SubSatS =>
        match width {
          8 => 114
          _ => 146
        }
    },
  )
}

///|
fn Code::pair(
  self : Code,
  first : @ir.Node,
  second : @ir.Node,
  i : Int32,
) -> Bool {
  match (first, second) {
    (Load(a, 0, 8), Load(b, 8, 8)) if a == b && !self.paged => {
      self.value(a)
      self.raw(b"\xfd\x00\x00\x00")
    }
    (Lanes(op, w, a, b), Lanes(next, size, ah, bh)) if op == next &&
      w == size &&
      ah < @ir.SLOTS + i &&
      bh < @ir.SLOTS + i => self.packed(op, w, a, ah, b, bh)
    _ => return false
  }
  self.simd = true
  self.with_index(0x22, VECTOR)
  self.raw(b"\xfd\x1d\x00")
  self.set(self.slot(@ir.SLOTS + i))
  self.get(VECTOR)
  self.raw(b"\xfd\x1d\x01")
  self.set(self.slot(@ir.SLOTS + i + 1))
  true
}

///|
fn Code::store_pair(self : Code, stores : Array[@ir.Store]) -> Bool {
  guard !self.paged && stores.length() == 2 else { return false }
  let lo = stores[0]
  let hi = stores[1]
  if lo.address != hi.address ||
    lo.offset != 0 ||
    hi.offset != 8 ||
    lo.bytes != 8 ||
    hi.bytes != 8 {
    return false
  }
  self.value(lo.address)
  self.vector(lo.value, hi.value)
  self.raw(b"\xfd\x0b\x00\x00")
  true
}
