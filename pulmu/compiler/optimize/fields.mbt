// SPDX-License-Identifier: MIT

///|
/// A cheap upper bound for a partial write. The common cases are
/// AL/AX = (old & ~field) | (src & field) and AH with an extra shift.
fn field_mask(nodes : Array[@ir.Node], id : Int32) -> UInt64 {
  guard id >= @ir.SLOTS else { return any_bits.may }
  match nodes[id - @ir.SLOTS] {
    Literal(n) => n
    Bin(And, _, k) if k >= @ir.SLOTS && nodes[k - @ir.SLOTS] is Literal(n) => n
    Bin(Eq, _, _) | Bin(Lt, _, _) | Bit(_, _) | EvenParity(_) => 1UL
    Load(_, _, 1 | 2 | 4 as w) => @ir.mask(w * 8)
    _ => any_bits.may
  }
}

///|
fn overlaps_field(nodes : Array[@ir.Node], id : Int32, mask : UInt64) -> Bool {
  if id >= @ir.SLOTS &&
    nodes[id - @ir.SLOTS] is Bin(Shl, a, k) &&
    k >= @ir.SLOTS &&
    nodes[k - @ir.SLOTS] is Literal(n) {
    return (field_mask(nodes, a) & (mask >> (n.to_int() & 63))) != 0UL
  }
  (field_mask(nodes, id) & mask) != 0UL
}

///|
/// Walk just one operand of each partial write. A shift may be peeled
/// only when the opposite shift is found and no requested bit was lost.
/// Bound the walk even for long strings of writes to the same register.
fn field_source(nodes : Array[@ir.Node], value : Int32, bits : UInt64) -> Int32 {
  let mut id = value
  let mut result = value
  let mut mask = bits
  let mut shift = 0
  for _ in 0..<8 {
    if id < @ir.SLOTS {
      break
    }
    match nodes[id - @ir.SLOTS] {
      Bin(Or, a, b) | Bin(Xor, a, b) =>
        if !overlaps_field(nodes, a, mask) {
          id = b
        } else if !overlaps_field(nodes, b, mask) {
          id = a
        } else {
          break
        }
      Bin(And, a, k) if k >= @ir.SLOTS &&
        nodes[k - @ir.SLOTS] is Literal(n) &&
        (n & mask) == mask => {
        if n == mask && shift == 0 {
          break
        }
        id = a
      }
      SignExtend(a, w) if (mask & @ir.mask(w)) == mask => id = a
      Bin(Shr, a, k) if shift == 0 &&
        k >= @ir.SLOTS &&
        nodes[k - @ir.SLOTS] is Literal(n) => {
        shift = n.to_int() & 63
        if (mask & (any_bits.may >> shift)) != mask {
          break
        }
        mask = mask << shift
        id = a
      }
      Bin(Shl, a, k) if shift != 0 &&
        k >= @ir.SLOTS &&
        nodes[k - @ir.SLOTS] is Literal(n) &&
        (n.to_int() & 63) == shift => {
        mask = mask >> shift
        shift = 0
        id = a
      }
      _ => break
    }
    if shift == 0 {
      result = id
    }
  }
  result
}

///|
/// Fold while assigning local SSA numbers, before dead nodes are
/// removed. Never retarget a load or drop its access check.
fn baseline_value(nodes : Array[@ir.Node], node : @ir.Node) -> Int32 {
  let id = @ir.SLOTS + nodes.length()
  match node {
    Bin(And, a, k) if a >= @ir.SLOTS &&
      k >= @ir.SLOTS &&
      nodes[k - @ir.SLOTS] is Literal(mask) => {
      let x = if combine_truncated(nodes, a, mask) is Some((base, op, n)) {
        append_immediate(nodes, base, op, n & mask)
      } else {
        field_source(nodes, a, mask)
      }
      let may = field_mask(nodes, x)
      if (may & mask.lnot()) == 0UL {
        return x
      }
      if (may & mask) == 0UL {
        nodes.push(Literal(0UL))
      } else if x >= @ir.SLOTS && nodes[x - @ir.SLOTS] is Literal(n) {
        nodes.push(Literal(n & mask))
      } else {
        nodes.push(if a == x { node } else { Bin(And, x, k) })
      }
      return @ir.SLOTS + nodes.length() - 1
    }
    Bin(op, a, k) if a >= @ir.SLOTS &&
      k >= @ir.SLOTS &&
      nodes[k - @ir.SLOTS] is Literal(n) &&
      combine_immediate(nodes, op, a, n) is Some((base, kind, imm)) =>
      return append_immediate(nodes, base, kind, imm)
    SignExtend(a, w) if a >= @ir.SLOTS => {
      let x = field_source(nodes, a, @ir.mask(w))
      if x >= @ir.SLOTS &&
        nodes[x - @ir.SLOTS] is SignExtend(_, width) &&
        width <= w {
        return x
      }
      nodes.push(if a == x { node } else { SignExtend(x, w) })
    }
    _ => nodes.push(node)
  }
  id
}
