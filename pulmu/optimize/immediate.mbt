// SPDX-License-Identifier: MIT

///|
/// Reassociate adjacent immediates. The change is local to the value
/// being used. Other consumers such as OF, CF or AF can still name
/// either original operand and the untruncated result.
fn combine_immediate(
  nodes : Array[@ir.Node],
  op : @ir.Binary,
  a : Int32,
  c : UInt64,
) -> (Int32, @ir.Binary, UInt64)? {
  guard a >= @ir.SLOTS &&
    nodes[a - @ir.SLOTS] is Bin(inner, x, k) &&
    k >= @ir.SLOTS &&
    nodes[k - @ir.SLOTS] is Literal(b) else {
    return None
  }
  match (op, inner) {
    (Add | Sub, Add | Sub) => {
      let first = if inner == Sub { 0UL - b } else { b }
      let delta = if op == Sub { first - c } else { first + c }
      Some((x, Add, delta))
    }
    (Xor, Xor) | (Or, Or) | (Mul, Mul) => Some((x, op, @ir.eval(op, b, c)))
    (Shl, Shl) | (Shr, Shr) | (Sar, Sar) => {
      let count = (b & 63UL) + (c & 63UL)
      if count < 64UL {
        Some((x, op, count))
      } else if op == Sar {
        Some((x, Sar, 63UL))
      } else {
        Some((x, Mul, 0UL))
      }
    }
    _ => None
  }
}

///|
/// In ( (x + b) mod 2^w + c ) mod 2^w the intermediate truncation
/// is redundant. Only move it through operations whose low bits are
/// independent of the discarded bits. Never cross a widening read.
fn combine_truncated(
  nodes : Array[@ir.Node],
  id : Int32,
  mask : UInt64,
) -> (Int32, @ir.Binary, UInt64)? {
  guard (mask & (mask + 1UL)) == 0UL &&
    id >= @ir.SLOTS &&
    nodes[id - @ir.SLOTS] is Bin(op, a, k) &&
    op is (Add | Sub | Mul | Or | Xor) &&
    k >= @ir.SLOTS &&
    nodes[k - @ir.SLOTS] is Literal(c) &&
    a >= @ir.SLOTS &&
    nodes[a - @ir.SLOTS] is Bin(And, before, m) &&
    m >= @ir.SLOTS &&
    nodes[m - @ir.SLOTS] is Literal(kept) &&
    (kept & mask) == mask else {
    return None
  }
  combine_immediate(nodes, op, before, c)
}

///|
fn emit_immediate(
  add : (@ir.Node) -> Int32,
  x : Int32,
  op : @ir.Binary,
  c : UInt64,
) -> Int32 {
  if op == Mul {
    if c == 0UL {
      return add(Literal(0UL))
    }
    if c == 1UL {
      return x
    }
    if c.popcnt() == 1 {
      return add(Bin(Shl, x, add(Literal(c.ctz().to_uint64()))))
    }
  } else if c == 0UL {
    return x
  }
  add(Bin(op, x, add(Literal(c))))
}

///|
fn append_immediate(
  nodes : Array[@ir.Node],
  x : Int32,
  op : @ir.Binary,
  n : UInt64,
) -> Int32 {
  emit_immediate(
    fn(node) {
      let id = @ir.SLOTS + nodes.length()
      nodes.push(node)
      id
    },
    x,
    op,
    n,
  )
}
