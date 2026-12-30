// SPDX-License-Identifier: MIT

///|
/// Recompute only the width facts needed by the final specialized IR.
/// No width is assumed for the architectural inputs or relocated PCs.
/// A node can supply its low dword even when its full result would
/// require all 64 bits. Truncation must be demanded by the consumer.
pub(all) struct WordPlan {
  low : FixedArray[Bool]
  full : FixedArray[Bool]
}

///|
pub fn word_plan(s : @ir.Step) -> WordPlan? {
  let n = s.nodes.length()
  guard n >= 3 &&
    n <= 256 &&
    s.nodes.any(node => {
      node is (Bin(_, _, _) | Bit(_, _) | Auxiliary(_, _, _) | EvenParity(_))
    }) else {
    return None
  }
  let v : Values = {
    nodes: s.nodes,
    seen: Map([]),
    facts: [],
    inputs: FixedArray::make(@ir.SLOTS, any_bits),
  }
  let low = FixedArray::make(n, false)
  let full = FixedArray::make(n, false)
  fn fits(id : Int32) -> Bool {
    v.bits(id).may <= 0xffffffffUL
  }
  fn count(id : Int32) -> Bool {
    // Wasm i64 masks a variable shift by 63 and i32 by 31.
    // Bits above bit five do not affect either operation.
    (v.bits(id).may & 32UL) == 0UL
  }
  let mut available = 0
  for i, node in s.nodes {
    let fact = v.infer(node)
    v.facts.push(fact)
    full[i] = fact.may <= 0xffffffffUL
    low[i] = match node {
      Bin(Add | Mul | Sub | And | Or | Xor, _, _) => true
      Bin(Shl, _, b) => count(b)
      Bin(Shr, a, b) => count(b) && fits(a)
      Bin(Sar, a, b) =>
        count(b) &&
        (
          v.bits(a).may < 0x80000000UL ||
          (
            a >= @ir.SLOTS &&
            s.nodes[a - @ir.SLOTS] is SignExtend(_, 8 | 16 | 32)
          )
        )
      Bin(Eq | Lt, a, b) => fits(a) && fits(b)
      Bit(_, bit) | Overflow(_, _, _, bit, _) => bit < 32
      Select(cond, _, _) => fits(cond)
      EvenParity(_) | Auxiliary(_, _, _) | SignExtend(_, 8 | 16 | 32) => true
      _ => false
    }
    if low[i] && full[i] {
      available += 1
    }
  }
  if available == 0 {
    None
  } else {
    Some({ low, full, })
  }
}
