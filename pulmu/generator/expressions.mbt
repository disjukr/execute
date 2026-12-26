// SPDX-License-Identifier: MIT

///|
fn binary(k : @ir.Binary, a : String, b : String) -> String {
  let op = match k {
    Add => "add"
    Sub => "sub"
    Mul => "mul"
    And => "and"
    Or => "or"
    Xor => "xor"
    Shl => "shl"
    Shr => "shr_u"
    Sar => "shr_s"
    Eq => return "(i64.extend_i32_u (i64.eq \{a} \{b}))"
    Lt => return "(i64.extend_i32_u (i64.lt_u \{a} \{b}))"
  }
  "(i64.\{op} \{a} \{b})"
}

///|
/// Expressions have fixed Wasm operands. No node numbers or operation
/// selectors for this graph are fetched from a runtime instruction.
fn Body::expression(self : Body, node : @ir.Node) -> String {
  fn v(id : Int32) -> String {
    self.value(id)
  }
  match node {
    Literal(n) => self.literal(n)
    CodeAddress(n) => self.address(n)
    Parameter(id) => {
      let delta = if id < 0 { "(i64.const 0)" } else { v(id) }
      "(call $address (local.get $frame) (local.get $p) \{delta})"
    }
    Bin(k, a, b) => binary(k, v(a), v(b))
    Select(a, b, c) => "(select \{v(c)} \{v(b)} (i64.eqz \{v(a)}))"
    Bit(a, n) => "(i64.and (i64.shr_u \{v(a)} (i64.const \{n})) (i64.const 1))"
    EvenParity(a) =>
      "(i64.and (i64.xor (i64.popcnt (i64.and \{v(a)} (i64.const 255))) (i64.const 1)) (i64.const 1))"
    Auxiliary(a, b, c) =>
      "(i64.and (i64.shr_u (i64.xor (i64.xor \{v(a)} \{v(b)}) \{v(c)}) (i64.const 4)) (i64.const 1))"
    Overflow(a, b, c, sign, sub) => {
      let mask = if sub { 0 } else { -1 }
      "(i64.and (i64.shr_u (i64.and (i64.xor (i64.xor \{v(a)} \{v(b)}) (i64.const \{mask})) (i64.xor \{v(a)} \{v(c)})) (i64.const \{sign})) (i64.const 1))"
    }
    Count(Population, a) => "(i64.popcnt \{v(a)})"
    Count(Leading | Reverse, a) => "(i64.clz \{v(a)})"
    Count(Trailing | Forward, a) => "(i64.ctz \{v(a)})"
    SignExtend(a, w) =>
      "(i64.shr_s (i64.shl \{v(a)} (i64.const \{64 - w})) (i64.const \{64 - w}))"
    Carry(a, b, mask, c) =>
      "(call $carry \{v(a)} \{v(b)} (i64.const \{mask}) \{v(c)})"
    Borrow(a, b, c) => "(call $borrow \{v(a)} \{v(b)} \{v(c)})"
    Quotient(a, b, c) => "(call $quotient \{v(a)} \{v(b)} \{v(c)})"
    ByteSwap(a, w) => "(call $swap \{v(a)} (i32.const \{w}))"
    Int32ToDouble(a, high) =>
      "(call $double \{v(a)} (i32.const \{high.to_int()}))"
    FloatEval(k, a, b, c, d, e) =>
      "(call $fp (i32.const \{k}) \{v(a)} \{v(b)} \{v(c)} \{v(d)} \{v(e)})"
    FloatMeta(_) => "(call $meta)"
    Float4(k, a, b, c, d, e) =>
      "(call $float4 (i32.const \{k}) \{v(a)} \{v(b)} \{v(c)} \{v(d)} \{v(e)})"
    Float4Half(_, true) => "(call $high)"
    Float4Half(_, false) => "(call $low)"
    FloatBinary(k, w, a, b) =>
      "(call $float (i32.const \{@handler.tag(@handler.floats, k)}) (i32.const \{w}) \{v(a)} \{v(b)})"
    Assist(k, a, b, c, d, e, f) => {
      let kind = if self.ins.op is CompareText(_, _, _) {
        "(i32.wrap_i64 \{immediate(0)})"
      } else {
        "(i32.const \{k})"
      }
      "(call $assist \{kind} \{v(a)} \{v(b)} \{v(c)} \{v(d)} \{v(e)} \{v(f)})"
    }
    Swizzle(a, b, c) => "(call $swizzle \{v(a)} \{v(b)} \{v(c)})"
    Shuffle(a, b, c, d, m) =>
      "(call $shuffle \{v(a)} \{v(b)} \{v(c)} \{v(d)} \{self.shuffle_mask(m)})"
    Narrow(w, signed, a, b) =>
      "(call $narrow (i32.const \{w}) (i32.const \{signed.to_int()} ) \{v(a)} \{v(b)})"
    MoveMask(w, a, b) => "(call $mask (i32.const \{w}) \{v(a)} \{v(b)})"
    PackedShift(k, w, a, b) =>
      "(call $shift (i32.const \{@handler.tag(@handler.shifts, k)}) (i32.const \{w}) \{v(a)} \{v(b)})"
    Lanes(k, w, a, b) =>
      "(call $lanes (i32.const \{@handler.tag(@handler.packed, k)}) (i32.const \{w}) \{v(a)} \{v(b)})"
    Load(ptr, offset, w) => {
      // Acquire once for a pure update. An ordinary store releases the
      // stripe itself. LOCK-prefixed forms still use the outer release.
      let keep = if self.step.single_update() {
        "(i32.or (local.get $locked) (i32.const 2))"
      } else {
        "(local.get $locked)"
      }
      "(call $read (local.get $frame) \{self.pointer(ptr)} (i32.const \{offset}) (i32.const \{w}) \{keep})"
    }
    TrapIf(_, _) | SkipIfZero(_, _) | CommitIf(_, _) | Check(_, _, _, _) =>
      abort("instruction effect used as a value")
  }
}
