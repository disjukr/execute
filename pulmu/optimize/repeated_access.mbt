// SPDX-License-Identifier: MIT

///|
/// Each translated operand in the initial iteration can be reused if
/// the exact address at the same instruction recurs on every back edge.
/// Track full-width affine register updates, including balanced PUSH/POP.
/// A loaded value has no stable provenance. Keep the actual loads and
/// stores in their original order even when two addresses may alias.
pub fn repeating_addresses(parts : Array[Fragment]) -> Array[Int32]? {
  guard parts.length() > 1 else { return None }
  let slots : FixedArray[(Int32, UInt64)?] = FixedArray::makei(@ir.SLOTS, i => {
    Some((i, 0UL))
  })
  let needed = FixedArray::make(@ir.SLOTS, false)
  let mut next = @ir.SLOTS
  for part in parts {
    next = next.max(@ir.SLOTS + part.step.nodes.length())
  }
  let starts = []
  let first = next
  for part in parts {
    let s = part.step
    guard !s.barrier && s.event is None else { return None }
    starts.push(next)
    let values : Array[(Int32, UInt64)?] = []
    fn expr(id : Int32) -> (Int32, UInt64)? {
      if id < @ir.SLOTS {
        slots[id]
      } else {
        values[id - @ir.SLOTS]
      }
    }
    for node in s.nodes {
      let value = match node {
        Literal(n) => Some((-1, n))
        CodeAddress(_) => None
        Bin(op, a, b) if op is (Add | Sub) =>
          match (expr(a), expr(b)) {
            (Some((root, x)), Some((-1, y))) =>
              Some((root, if op == Add { x + y } else { x - y }))
            (Some((-1, x)), Some((root, y))) if op == Add => Some((root, x + y))
            _ => None
          }
        Check(a, _, _, _) => {
          guard expr(a) is Some((root, _)) else { return None }
          if root >= 0 {
            needed[root] = true
          }
          next += 1
          None
        }
        Bin(_, _, _)
        | Bit(_, _)
        | EvenParity(_)
        | Auxiliary(_, _, _)
        | Overflow(_, _, _, _, _)
        | Load(_, _, _)
        | Select(_, _, _)
        | Carry(_, _, _, _)
        | Borrow(_, _, _) => None
        _ => return None
      }
      values.push(value)
    }
    let updates = s.writes.map(w => expr(w.1))
    for i, w in s.writes {
      slots[w.0] = updates[i]
    }
  }
  for slot, used in needed {
    if used && slots[slot] != Some((slot, 0UL)) {
      return None
    }
  }
  if first < next {
    Some(starts)
  } else {
    None
  }
}
