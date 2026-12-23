// SPDX-License-Identifier: MIT

///|
fn Code::as_float(self : Code, w : Int32, a : Int32) -> Unit {
  self.value(a)
  if w == 32 {
    self.raw(b"\xa7\xbe")
  } else {
    self.op(0xbf)
  }
}

///|
fn Code::float_bits(self : Code, w : Int32) -> Unit {
  if w == 32 {
    self.raw(b"\xbc\xad")
  } else {
    self.op(0xbd)
  }
}

///|
fn Code::float_binary(
  self : Code,
  op : @x86.FloatOp,
  w : Int32,
  a : Int32,
  b : Int32,
) -> Unit {
  if op != FSqrt {
    self.as_float(w, a)
  }
  self.as_float(w, b)
  let delta = if w == 32 { 0 } else { 14 }
  match op {
    Predicate(p) => {
      self.op((if w == 32 { 0x5b } else { 0x61 }) + p * 2)
      self.op(0xad)
      return
    }
    FAdd => self.op(0x92 + delta)
    FSub => self.op(0x93 + delta)
    FMul => self.op(0x94 + delta)
    FDiv => self.op(0x95 + delta)
    FSqrt => self.op(0x91 + delta)
    _ => abort("unlowered float operation")
  }
  self.float_bits(w)
}
