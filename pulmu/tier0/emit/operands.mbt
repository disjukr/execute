// SPDX-License-Identifier: MIT

///|
pub const BASE_PC = 0x1000000UL

///|
pub const RELATIVE = 17

///|
pub const EXTRA = 0x16789

///|
pub const FIELD = 0x5a53UL

///|
pub const SELECTOR = 0x6385

///|
/// A selector can encode 256 different source maps. Use distinct
/// non-identity masks for the template so select_bytes retains the
/// shuffle node. The handler reads the real maps from the operands.
pub const MAP0 = 0x0102030405060708UL

///|
pub const MAP1 = 0x1112131415161718UL

///|
pub const MAP2 = 0x090a0b0c0d0e0f10UL

///|
pub const MAP3 = 0x191a1b1c1d1e1f00UL

///|
/// Compile a single lifted instruction to straight-line Wasm. Checked
/// translations are the only per-call storage outside Wasm locals.
priv struct Body {
  ins : @x86.Instruction
  step : @ir.Step
  pointers : Map[Int32, Int32]
}

///|
fn immediate(index : Int32) -> String {
  "(i64.load $state offset=\{(@handler.IMMEDIATE + index) * 8} (local.get $p))"
}

///|
fn next_address() -> String {
  "(i64.load $state offset=\{@handler.NEXT * 8} (local.get $p))"
}

///|
fn register(index : Int32) -> String {
  "(i32.load8_u $state offset=\{@handler.REGISTERS * 8 + index} (local.get $p))"
}

///|
fn Body::pointer(self : Body, id : Int32) -> String {
  "(i32.add (local.get $checks) (i32.const \{self.pointers[id]}))"
}

///|
/// The physical slots in FXSAVE, FXRSTOR and VZERO are fixed even
/// when they coincide with a representative's operand number.
fn Body::slot(self : Body, id : Int32) -> String {
  let first = @handler.FIRST
  if !(self.ins.op is (X87(_, _) | Vzero(_))) {
    if id >= first && id < first + 3 {
      return register(id - first)
    }
    for bank in [@ir.XMM, @ir.YMM_HIGH, @ir.ST] {
      let n = id - bank - 2 * first
      if n >= 0 && n < 6 {
        let offset = (n & 1) +
          (if bank == @ir.YMM_HIGH { @ir.YMM_HIGH - @ir.XMM } else { 0 })
        return "(i32.add \{register(n / 2)} (i32.const \{offset}))"
      }
    }
  }
  "(i32.const \{id})"
}

///|
/// MMX names the physical stack after enter_mmx. Select from the
/// lifter's rotated SSA results, before any stack writes are committed.
fn Body::mmx(self : Body, id : Int32) -> String {
  let slot = self.slot(id)
  let mut select = "(i64.const 0)"
  for (dst, src) in self.step.writes {
    if dst >= @ir.ST && dst < @ir.ST + 16 && (dst & 1) == (id & 1) {
      guard src >= @ir.SLOTS else { abort("unrotated MMX input") }
      select = "(select (local.get $t\{src}) \{select} (i32.eq \{slot} (i32.const \{dst})))"
    }
  }
  select
}

///|
fn Body::value(self : Body, id : Int32) -> String {
  if id >= @ir.SLOTS {
    return "(local.get $t\{id})"
  }
  if id >= @ir.ST + 2 * @handler.FIRST &&
    id < @ir.ST + 2 * @handler.FIRST + 6 &&
    !(self.ins.op is (X87(_, _) | Vzero(_) | Vex(_, _, _, _, _))) {
    return self.mmx(id)
  }
  let slot = self.slot(id)
  if id >= @handler.FIRST && id < @handler.FIRST + 3 {
    // A literal and a register have identical arithmetic semantics.
    // The handler consumes the literal without reading an unused slot.
    return "(call $integer (local.get $frame) (local.get $p) \{slot})"
  }
  "(call $load (local.get $frame) \{slot})"
}

///|
fn Body::literal(self : Body, v : UInt64) -> String {
  match self.ins.op {
    Ret(_) | FarReturn(_, _) if v >= EXTRA.to_uint64() &&
      v <= (EXTRA + 40).to_uint64() =>
      "(i64.add \{immediate(0)} (i64.const \{v - EXTRA.to_uint64()}))"
    BitTest(_, _, Imm(_))
    | AdjustRadix(_, _)
    | X87(_, _)
    | PackedShift(_, _, Imm(_))
    | MoveOffset(_, _, _)
    | FarImmediate(_, _) if v == FIELD => immediate(0)
    FarImmediate(_, _) if v == SELECTOR.to_uint64() => immediate(1)
    _ => "(i64.const \{v})"
  }
}

///|
fn Body::shuffle_mask(self : Body, v : UInt64) -> String {
  match self.ins.op {
    Shuffle(_, _, _, _) | Vex(Rearrange(_, _, _, _), _, _, _, _) =>
      match v {
        MAP0 => immediate(0)
        MAP1 => immediate(1)
        MAP2 => immediate(2)
        MAP3 => immediate(3)
        _ => abort("unbound shuffle mask")
      }
    _ => "(i64.const \{v})"
  }
}

///|
fn Body::address(self : Body, a : UInt64) -> String {
  if a == BASE_PC {
    self.value(@ir.PC)
  } else if a == BASE_PC + 1UL {
    next_address()
  } else if a == BASE_PC + 1UL + RELATIVE.to_uint64() {
    immediate(0)
  } else {
    abort("unbound code address")
  }
}
