// SPDX-License-Identifier: MIT

///|
/// Renaming is shared by construction and compaction. Literal fields
/// such as widths and byte offsets never participate in value numbering.
fn map_inputs(n : @ir.Node, rename : (Int32) -> Int32) -> @ir.Node {
  match n {
    Literal(_) | CodeAddress(_) | Parameter(_) => n
    Swizzle(a, ah, b) => Swizzle(rename(a), rename(ah), rename(b))
    Shuffle(a, b, c, d, m) =>
      Shuffle(rename(a), rename(b), rename(c), rename(d), m)
    Narrow(w, signed, a, b) => Narrow(w, signed, rename(a), rename(b))
    MoveMask(w, a, b) => MoveMask(w, rename(a), rename(b))
    PackedShift(kind, w, a, n) => PackedShift(kind, w, rename(a), rename(n))
    Lanes(op, w, a, b) => Lanes(op, w, rename(a), rename(b))
    Assist(code, a, ah, b, bh, n, m) =>
      Assist(
        code,
        rename(a),
        rename(ah),
        rename(b),
        rename(bh),
        rename(n),
        rename(m),
      )
    FloatEval(code, a, ah, b, bh, ctrl) =>
      FloatEval(
        code,
        rename(a),
        rename(ah),
        rename(b),
        rename(bh),
        rename(ctrl),
      )
    FloatMeta(a) => FloatMeta(rename(a))
    Float4(op, a, ah, b, bh, ctrl) =>
      Float4(op, rename(a), rename(ah), rename(b), rename(bh), rename(ctrl))
    Float4Half(a, high) => Float4Half(rename(a), high)
    FloatBinary(op, w, a, b) => FloatBinary(op, w, rename(a), rename(b))
    Int32ToDouble(a, high) => Int32ToDouble(rename(a), high)
    SignExtend(a, w) => SignExtend(rename(a), w)
    Quotient(hi, lo, d) => Quotient(rename(hi), rename(lo), rename(d))
    Bin(op, a, b) => Bin(op, rename(a), rename(b))
    Select(c, y, z) => Select(rename(c), rename(y), rename(z))
    SkipIfZero(a, next) => SkipIfZero(rename(a), next)
    CommitIf(a, writes) =>
      CommitIf(rename(a), writes.map(w => (w.0, rename(w.1))))
    TrapIf(a, reason) => TrapIf(rename(a), reason)
    Check(a, w, aligned, write) => Check(rename(a), w, aligned, write)
    Load(a, offset, w) => Load(rename(a), offset, w)
    Count(kind, a) => Count(kind, rename(a))
    Bit(a, pos) => Bit(rename(a), pos)
    EvenParity(a) => EvenParity(rename(a))
    Auxiliary(a, b, r) => Auxiliary(rename(a), rename(b), rename(r))
    Overflow(a, b, r, sign, sub) =>
      Overflow(rename(a), rename(b), rename(r), sign, sub)
    ByteSwap(a, bits) => ByteSwap(rename(a), bits)
    Carry(a, b, m, c) => Carry(rename(a), rename(b), m, rename(c))
    Borrow(a, b, c) => Borrow(rename(a), rename(b), rename(c))
  }
}

///|
priv struct Values {
  nodes : Array[@ir.Node]
  seen : Map[@ir.Node, Int32]
  facts : Array[Bits]
  inputs : FixedArray[Bits]
}

///|
fn Values::add(self : Values, node : @ir.Node) -> Int32 {
  let pure = !(node
    is (Check(_, _, _, _)
    | Load(_, _, _)
    | FloatEval(_, _, _, _, _, _)
    | FloatMeta(_)
    | Float4(_, _, _, _, _, _)
    | Float4Half(_, _)
    | CommitIf(_, _)
    | SkipIfZero(_, _)
    | TrapIf(_, _)))
  if pure && self.seen.get(node) is Some(other) {
    return other
  }
  let facts = self.infer(node)
  if pure && !(node is Literal(_)) && facts.must == facts.may {
    return self.add(Literal(facts.must))
  }
  let id = @ir.SLOTS + self.nodes.length()
  self.nodes.push(node)
  self.facts.push(facts)
  if pure {
    self.seen[node] = id
  }
  id
}

///|
fn Values::constant(self : Values, id : Int32) -> UInt64? {
  let facts = self.bits(id)
  if facts.must == facts.may {
    Some(facts.must)
  } else {
    None
  }
}

///|
fn Values::immediate(
  self : Values,
  x : Int32,
  op : @ir.Binary,
  c : UInt64,
) -> Int32 {
  emit_immediate(node => self.add(node), x, op, c)
}

///|
fn Values::binary(
  self : Values,
  op : @ir.Binary,
  left : Int32,
  right : Int32,
) -> Int32 {
  let commutative = op is (And | Or | Xor | Add | Mul | Eq)
  let flip = commutative &&
    (
      self.constant(left) is Some(_) ||
      (self.constant(right) is None && left > right)
    )
  let (a, b) = if flip { (right, left) } else { (left, right) }
  if a == b {
    match op {
      And | Or => return a
      Sub | Xor | Lt => return self.add(Literal(0UL))
      Eq => return self.add(Literal(1UL))
      _ => ()
    }
  }
  if self.constant(b) is Some(y) {
    if self.constant(a) is Some(x) {
      return self.add(Literal(@ir.eval(op, x, y)))
    }
    if y == 0UL {
      match op {
        And | Lt | Mul => return b
        Eq => ()
        _ => return a
      }
    }
    if combine_immediate(self.nodes, op, a, y) is Some((x, kind, imm)) {
      return self.immediate(x, kind, imm)
    }
    if op == Mul && y.popcnt() == 1 {
      return self.immediate(a, op, y)
    }
    if op == Or && (self.bits(a).must & y) == y {
      return a
    }
    if op == And {
      if (self.bits(a).may & y.lnot()) == 0UL {
        return a
      }
      if a >= @ir.SLOTS {
        let x = if combine_truncated(self.nodes, a, y)
          is Some((base, kind, imm)) {
          self.immediate(base, kind, imm & y)
        } else {
          field_source(self.nodes, a, y)
        }
        if x != a {
          if (self.bits(x).may & y.lnot()) == 0UL {
            return x
          }
          return self.add(Bin(And, x, b))
        }
        match self.nodes[a - @ir.SLOTS] {
          Bin(And, x, m) if self.constant(m) is Some(mask) =>
            return self.add(Bin(And, x, self.add(Literal(mask & y))))
          _ => ()
        }
      }
    }
  }
  self.add(Bin(op, a, b))
}

///|
fn Values::fold(self : Values, n : @ir.Node) -> Int32 {
  match n {
    Quotient(hi, lo, d) =>
      if self.constant(hi) is Some(h) &&
        self.constant(lo) is Some(l) &&
        self.constant(d) is Some(divisor) &&
        h < divisor {
        return self.add(Literal(@ir.quotient(h, l, divisor)))
      }
    Bin(op, a, b) => return self.binary(op, a, b)
    CommitIf(a, _) | TrapIf(a, 21) if self.bits(a).may == 0UL =>
      return self.add(Literal(0UL))
    Lanes(op, w, a, b) => {
      if a == b && op is (Xor | Sub | Greater | AndNot) {
        return self.add(Literal(0UL))
      }
      if self.constant(a) is Some(x) && self.constant(b) is Some(y) {
        return self.add(Literal(@ir.lanes(op, w, x, y)))
      }
    }
    Shuffle(a, b, c, d, m) =>
      match m {
        0x0706050403020100UL => return a
        0x0f0e0d0c0b0a0908UL => return b
        0x1716151413121110UL => return c
        0x1f1e1d1c1b1a1918UL => return d
        _ => ()
      }
    PackedShift(kind, w, a, n) =>
      if self.constant(n) is Some(y) {
        if y == 0UL {
          return a
        }
        if self.constant(a) is Some(x) {
          return self.add(Literal(@ir.packed_shift(kind, w, x, y)))
        }
      }
    MoveMask(w, a, b) =>
      if self.constant(a) is Some(x) && self.constant(b) is Some(y) {
        return self.add(Literal(@ir.move_mask(w, x, y)))
      }
    Check(ptr, width, true, write) =>
      if (self.bits(ptr).may & (width - 1).to_uint64()) == 0UL {
        return self.add(Check(ptr, width, false, write))
      }
    Select(c, yes, no) => {
      if yes == no || self.bits(c).must != 0UL {
        return yes
      }
      if self.constant(c) is Some(v) {
        return if v == 0UL { no } else { yes }
      }
    }
    EvenParity(a) =>
      if self.constant(a) is Some(x) {
        return self.add(Literal((((x & 255UL).popcnt() & 1) == 0).to_uint64()))
      }
    Auxiliary(a, b, r) =>
      if self.constant(a) is Some(x) &&
        self.constant(b) is Some(y) &&
        self.constant(r) is Some(z) {
        return self.add(Literal(@ir.auxiliary(x, y, z)))
      }
    Overflow(a, b, r, sign, sub) =>
      if self.constant(a) is Some(x) &&
        self.constant(b) is Some(y) &&
        self.constant(r) is Some(z) {
        return self.add(Literal(@ir.overflow(x, y, z, sign, sub)))
      }
    Count(kind, a) =>
      if self.constant(a) is Some(x) {
        return self.add(Literal(@ir.count(kind, x)))
      }
    Int32ToDouble(a, high) =>
      if self.constant(a) is Some(x) {
        return self.add(Literal(@ir.int32_to_double(x, high)))
      }
    SignExtend(a, w) => {
      if self.bits(a).may < 1UL << (w - 1) {
        return a
      }
      if a >= @ir.SLOTS {
        let field = field_source(self.nodes, a, @ir.mask(w))
        if field < @ir.SLOTS {
          return self.add(SignExtend(field, w))
        }
        match self.nodes[field - @ir.SLOTS] {
          SignExtend(x, bits) =>
            return if bits <= w { field } else { self.add(SignExtend(x, w)) }
          Bin(And, x, b) if (self.bits(b).must & @ir.mask(w)) == @ir.mask(w) =>
            return self.add(SignExtend(x, w))
          _ => return self.add(SignExtend(field, w))
        }
      }
    }
    ByteSwap(a, w) =>
      if self.constant(a) is Some(x) {
        return self.add(Literal(@ir.swap(x, w)))
      }
    Carry(a, b, m, c) =>
      if self.constant(a) is Some(x) &&
        self.constant(b) is Some(y) &&
        self.constant(c) is Some(z) {
        return self.add(Literal(@flags.carry(x, y, m, z != 0UL).to_uint64()))
      }
    Borrow(a, b, c) =>
      if self.constant(a) is Some(x) &&
        self.constant(b) is Some(y) &&
        self.constant(c) is Some(z) {
        return self.add(Literal(@flags.borrow(x, y, z != 0UL).to_uint64()))
      }
    _ => ()
  }
  self.add(n)
}
