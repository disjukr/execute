// SPDX-License-Identifier: MIT

///|
/// Every value is a multiple of 2^unit with absolute value at most
/// 2^top. These are closed bounds, not estimates from sample values.
/// Rounding to nearest binary32 preserves both properties if the
/// interval contains only zero and normal finite multiples.
priv struct Binary32 {
  unit : Int32
  top : Int32
}

///|
priv struct LoopFloats {
  ranges : Map[Int32, Binary32]
  guards : Array[Int32]
}

///|
/// The generated entry guard checks every independent input, including
/// upper words copied into the low lane by a previous instruction.
/// Only direct low lanes qualify. Resolve masks and partial XMM writes
/// before deciding whether a definition can use an existing proof.
fn LoopFloats::operand(
  self : LoopFloats,
  v : Values,
  arg : Int32,
) -> (Int32, Binary32)? {
  let mut id = arg
  let mask = 0xffffffffUL
  for _ in 0..<12 {
    if self.ranges.get(id) is Some(range) {
      return Some((id, range))
    }
    if id < @ir.SLOTS {
      guard id >= @ir.XMM && id < @ir.MXCSR else { return None }
      if !self.guards.contains(id) {
        self.guards.push(id)
      }
      return Some((id, { unit: -58, top: 2, }))
    }
    match v.nodes[id - @ir.SLOTS] {
      Bin(And, a, b) if (v.bits(b).must & mask) == mask => id = a
      Bin(Or, a, b) | Bin(Xor, a, b) if (v.bits(b).may & mask) == 0UL => id = a
      Bin(Or, a, b) | Bin(Xor, a, b) if (v.bits(a).may & mask) == 0UL => id = b
      Literal(0UL) => return Some((id, { unit: 0, top: 0, }))
      _ => return None
    }
  }
  None
}

///|
/// A masked and already sticky precision exception permits dropping
/// the metadata only after ruling out every other exception. Addition
/// (including cancellation) keeps the finer quantum. Multiplication
/// adds both exponents. A failed proof rejects the whole speculation.
fn LoopFloats::lower(
  self : LoopFloats,
  v : Values,
  code : Int32,
  a : Int32,
  b : Int32,
) -> Int32? {
  let small = code == @fp.code(@fp.COPY, @fp.I32, @fp.I32, @fp.F32, sse=true)
  let large = code == @fp.code(@fp.COPY, @fp.I64, @fp.I64, @fp.F32, sse=true)
  let (node, range) : (@ir.Node, Binary32) = if small || large {
    guard a == b else { return None }
    if v.constant(a) == Some(0UL) {
      return Some(a)
    }
    let zero = v.add(Literal(0UL))
    (
      FloatEval(code, a, zero, a, zero, @ir.MXCSR),
      { unit: 0, top: if small { 31 } else { 63 }, },
    )
  } else {
    let op = code & 31
    guard (op == @fp.ADD || op == @fp.SUB || op == @fp.MUL) &&
      code == @fp.code(op, @fp.F32, @fp.F32, @fp.F32, sse=true) &&
      self.operand(v, a) is Some((x, left)) &&
      self.operand(v, b) is Some((y, right)) else {
      return None
    }
    return left.operation(v, self.ranges, op, x, y, right)
  }
  range.insert_value(v, self.ranges, node)
}

///|
fn Binary32::combine_bounds(
  left : Binary32,
  right : Binary32,
  mul : Bool,
) -> Binary32 {
  if mul {
    { unit: left.unit + right.unit, top: left.top + right.top, }
  } else {
    { unit: left.unit.min(right.unit), top: left.top.max(right.top) + 1, }
  }
}

///|
fn Binary32::fits_normal(range : Binary32) -> Bool {
  range.unit >= -126 && range.top <= 127
}

///|
/// Operands already satisfy their respective SSE or x87 entry
/// contracts. Both require the same per-operation binary32 proof.
fn Binary32::operation(
  left : Binary32,
  v : Values,
  ranges : Map[Int32, Binary32],
  op : Int32,
  x : Int32,
  y : Int32,
  right : Binary32,
) -> Int32? {
  let range = left.combine_bounds(right, op == @fp.MUL)
  let action : @x86.FloatOp = if op == @fp.MUL {
    FMul
  } else if op == @fp.ADD {
    FAdd
  } else {
    FSub
  }
  range.insert_value(v, ranges, FloatBinary(action, 32, x, y))
}

///|
fn Binary32::insert_value(
  range : Binary32,
  v : Values,
  ranges : Map[Int32, Binary32],
  node : @ir.Node,
) -> Int32? {
  guard range.fits_normal() else { return None }
  let id = v.add(node)
  ranges[id] = range
  v.facts[id - @ir.SLOTS] = { must: 0UL, may: 0xffffffffUL, }
  Some(id)
}
