// SPDX-License-Identifier: MIT

///|
fn Code::vector(self : Code, lo : Int32, hi : Int32) -> Unit {
  if lo >= @ir.SLOTS && hi == lo + 1 {
    for i = self.vector_count - 1; i >= 0; i = i - 1 {
      if self.vector_ids[i] == lo {
        self.get(VECTOR_SOURCE + i)
        return
      }
    }
  } else if hi >= @ir.SLOTS && lo == hi + 1 {
    // A whole-word swap may have disappeared in the IR. Keep the
    // reversal in SIMD when both halves still live in the same vector.
    for i = self.vector_count - 1; i >= 0; i = i - 1 {
      if self.vector_ids[i] == hi {
        self.get(VECTOR_SOURCE + i)
        self.get(VECTOR_SOURCE + i)
        self.raw(
          b"\xfd\x0d\x08\x09\x0a\x0b\x0c\x0d\x0e\x0f\x00\x01\x02\x03\x04\x05\x06\x07",
        )
        return
      }
    }
  }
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
  } else if op is (MulEvenU | MulEvenS) {
    // Pack dwords 0 and 2 in the low half for i64x2.extmul_low_i32x4.
    for (lo, hi) in [(a, ah), (b, bh)] {
      self.value(lo)
      self.op(0xa7)
      self.raw(b"\xfd\x11")
      self.value(hi)
      self.op(0xa7)
      self.raw(b"\xfd\x1c\x01")
    }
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
      MulHighS | MulHighU => {
        let low = if op == MulHighS { 188 } else { 190 }
        self.with_index(0xfd, low)
        self.vector(a, ah)
        self.vector(b, bh)
        self.with_index(0xfd, low + 1)
        self.raw(
          b"\xfd\x0d\x02\x03\x06\x07\x0a\x0b\x0e\x0f\x12\x13\x16\x17\x1a\x1b\x1e\x1f",
        )
        return
      }
      MultiplyAdd => 186
      MulEvenS => 220
      MulEvenU => 222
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
      MinU | MaxU | MinS | MaxS => {
        let base = match width {
          8 => 118
          16 => 150
          _ => 182
        }
        base +
        (if op is (MinU | MaxU) { 1 } else { 0 }) +
        (if op is (MaxS | MaxU) { 2 } else { 0 })
      }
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
  target~ : Int32 = -1,
) -> Bool {
  match (first, second) {
    (FloatEval(code, a, ah, b, bh, ctrl), FloatMeta(id)) if id == @ir.SLOTS + i &&
      (code & 16384) != 0 &&
      (((code >> 11) & 7) is (@fp.F32 | @fp.F64) || @ir.sse_integer(code)) => {
      let dest = self.slot(id)
      let meta = self.slot(id + 1)
      let fast = self.nearest_sse(code, a, b, ctrl, dest, meta)
      if ((code >> 11) & 7) == @fp.F32 {
        // A complemented descriptor requests one packed return word.
        self.float_eval(code.lnot(), a, ah, b, bh, ctrl)
        self.tee(meta)
        self.raw(b"\xa7\xad")
        self.set(dest)
        self.get(meta)
        self.lit(32UL)
        self.op(0x88)
      } else {
        self.float_eval(code, a, ah, b, bh, ctrl)
        self.set(dest)
        self.with_index(0x10, if self.paged { 2 } else { 1 })
      }
      self.set(meta)
      if fast {
        self.op(0x0b)
      }
      return true
    }
    (Int32ToDouble(a, false), Int32ToDouble(b, true)) if a == b => {
      self.value(a)
      // i64x2.splat, f64x2.convert_low_i32x4_s
      self.raw(b"\xfd\x12\xfd\xfe\x01")
    }
    (Swizzle(a, ah, b), Swizzle(c, ch, bh)) if a == c &&
      ah == ch &&
      bh < @ir.SLOTS + i => self.swizzle(a, ah, b, bh)
    (Shuffle(a, b, c, d, lo), Shuffle(e, f, g, h, hi)) if a == e &&
      b == f &&
      c == g &&
      d == h => self.shuffle(a, b, c, d, lo, hi)
    (PackedShift(kind, w, a, n), PackedShift(kind2, w2, b, m)) if kind == kind2 &&
      w == w2 &&
      n == m &&
      b < @ir.SLOTS + i => self.packed_shift(kind, w, a, b, n)
    (Narrow(w, signed, a, b), Narrow(w2, signed2, c, d)) if w == w2 &&
      signed == signed2 &&
      c < @ir.SLOTS + i &&
      d < @ir.SLOTS + i => self.narrow(w, signed, a, b, c, d)
    (Load(a, 0, 8), Load(b, 8, 8)) if a == b => {
      let split = self.may_split(a, 16)
      if split {
        // Both pages have been checked before taking the lock. They
        // need not be adjacent in host memory.
        self.crosses(a, 16)
        self.raw(b"\x04\x7b")
        self.split_op(a, 0, 8, None)
        self.raw(b"\xfd\x12")
        self.split_op(a, 8, 8, None)
        self.raw(b"\xfd\x1e\x01\x05")
      }
      self.value(a)
      self.raw(b"\xfd\x00\x00\x00")
      if split {
        self.op(0x0b)
      }
    }
    (Lanes(op, w, a, b), Lanes(next, size, ah, bh)) if op == next &&
      w == size &&
      ah < @ir.SLOTS + i &&
      bh < @ir.SLOTS + i => self.packed(op, w, a, ah, b, bh)
    _ => return false
  }
  self.vector_results(i, target~)
  true
}

///|
fn Code::vector_results(self : Code, i : Int32, target~ : Int32 = -1) -> Unit {
  // Keep packed results in dedicated v128 locals. A shuffle,
  // store or ALU use can consume it directly. Scalar uses, including
  // fault paths, extract the original lane lazily in Code::value.
  // VECTOR is separate so speculative FP arithmetic cannot clobber it.
  let dest = if target >= 0 { target } else { self.vector_count }
  if dest < self.vector_ids.length() {
    self.vector_ids[dest] = @ir.SLOTS + i
    self.set(VECTOR_SOURCE + dest)
    self.vector_count = self.vector_count.max(dest + 1)
    return
  }
  self.tee(VECTOR)
  self.raw(b"\xfd\x1d\x00")
  self.set(self.slot(@ir.SLOTS + i))
  self.get(VECTOR)
  self.raw(b"\xfd\x1d\x01")
  self.set(self.slot(@ir.SLOTS + i + 1))
}

///|
fn Code::store_pair(self : Code, stores : Array[@ir.Store]) -> Bool {
  guard stores.length() == 2 else { return false }
  let lo = stores[0]
  let hi = stores[1]
  if lo.address != hi.address ||
    lo.offset != 0 ||
    hi.offset != 8 ||
    lo.bytes != 8 ||
    hi.bytes != 8 {
    return false
  }
  let split = self.may_split(lo.address, 16)
  if split {
    self.crosses(lo.address, 16)
    self.raw(b"\x04\x40")
    self.split_op(lo.address, 0, 8, Some(lo.value))
    self.split_op(lo.address, 8, 8, Some(hi.value))
    self.op(0x05)
  }
  self.value(lo.address)
  self.vector(lo.value, hi.value)
  self.raw(b"\xfd\x0b\x00\x00")
  if split {
    self.op(0x0b)
  }
  true
}

///|
fn Code::shuffle(
  self : Code,
  a : Int32,
  b : Int32,
  c : Int32,
  d : Int32,
  lo : UInt64,
  hi : UInt64,
) -> Unit {
  // SHUFPS may name a different input vector for the upper lanes,
  // even when both operands designate the same XMM register.
  let x = lo & 31UL
  let y = hi & 31UL
  if (x & 3UL) == 0UL &&
    (x & 7UL) == (y & 7UL) &&
    lo == 0x0302010003020100UL + x * 0x0101010101010101UL &&
    hi == 0x0302010003020100UL + y * 0x0101010101010101UL {
    let ids = [a, b, c, d]
    let source = ids[x.to_int() >> 3]
    if ids[y.to_int() >> 3] == source {
      self.value(source)
      if (x & 4UL) != 0UL {
        self.lit(32UL)
        self.op(0x88)
      }
      self.raw(b"\xa7\xfd\x11")
      return
    }
  }
  self.vector(a, b)
  self.vector(c, d)
  self.raw(b"\xfd\x0d")
  for mask in [lo, hi] {
    for i in 0..<8 {
      self.op(((mask >> (i * 8)) & 31UL).to_int())
    }
  }
}

///|
fn Code::packed_shift(
  self : Code,
  kind : @x86.ShiftKind,
  w : Int32,
  a : Int32,
  b : Int32,
  n : Int32,
) -> Unit {
  self.vector(a, b)
  self.value(n)
  self.op(0xa7)
  let base = match w {
    16 => 139
    32 => 171
    _ => 203
  }
  self.with_index(
    0xfd,
    base +
    (match kind {
      Left => 0
      Arithmetic => 1
      _ => 2
    }),
  )
}

///|
fn Code::narrow(
  self : Code,
  w : Int32,
  signed : Bool,
  a : Int32,
  b : Int32,
  c : Int32,
  d : Int32,
) -> Unit {
  self.vector(a, b)
  self.vector(c, d)
  self.with_index(
    0xfd,
    (if w == 8 { 101 } else { 133 }) + (if signed { 0 } else { 1 }),
  )
}

///|
/// i8x16.swizzle zeros indices >= 16. Clear the three index bits
/// ignored by PSHUFB while preserving the high bit that requests zero.
fn Code::swizzle(
  self : Code,
  a : Int32,
  ah : Int32,
  b : Int32,
  bh : Int32,
) -> Unit {
  self.vector(a, ah)
  self.vector(b, bh)
  self.raw(b"\xfd\x0c")
  for _ in 0..<16 {
    self.op(0x8f)
  }
  self.raw(b"\xfd\x4e\xfd\x0e")
}
