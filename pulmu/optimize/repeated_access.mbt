// SPDX-License-Identifier: MIT

///|
pub(all) struct Repeated {
  starts : Array[Int32]
  forwarded : (@ir.Step, Cycle)?
}

///|
/// Each translated operand in the initial iteration can be reused if
/// the exact address at the same instruction recurs on every back edge.
/// Track full-width affine register updates, including balanced PUSH/POP.
/// A loaded value has no stable provenance. Preserve memory operations
/// in order except for loads satisfied by the word just stored.
pub fn repeating_addresses(parts : Array[Fragment]) -> Repeated? {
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
  let addresses = []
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
          guard expr(a) is Some((root, offset)) else { return None }
          addresses.push((root, offset))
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
    Some({ starts, forwarded: forward_spills(parts, addresses), })
  } else {
    None
  }
}

///|
/// Only the checked inner loop may forward stores. Its first iteration
/// proved the complete read and write spans and excluded code aliases.
/// A single group of whole words in one page has no hidden overlaps.
/// Keep the stores in order, forwarding the last definition of each word.
fn forward_spills(
  parts : Array[Fragment],
  addresses : Array[(Int32, UInt64)],
) -> (@ir.Step, Cycle)? {
  guard (parts[0].grouped_stores || parts[0].step.stores.length() == 1) &&
    !parts[0].step.nodes.any(n => n is Load(_, _, _)) &&
    addresses.length() > 1 &&
    parts[1:].all(p => p.step.stores.is_empty()) &&
    parts[0].step.stores.all(w => w.bytes == 8 && (w.offset & 7) == 0) else {
    return None
  }
  let s = baseline_parts(parts.map(p => p.step), false, true)[0].step
  let (root, base) = addresses[0]
  let words = Map([])
  for w in s.stores {
    words[w.offset.to_uint64()] = w.value
  }
  let mut checked = 0
  let mut ptr = -1
  let mut start = 0UL
  let copies = Map([])
  fn resolve(id : Int32) -> Int32 {
    copies.get(id).unwrap_or(id)
  }
  for i, n in s.nodes {
    let id = @ir.SLOTS + i
    match n {
      Check(_, _, _, true) if checked == 0 && id == s.stores[0].address =>
        checked += 1
      Check(_, _, _, false) if checked > 0 && checked < addresses.length() => {
        let (other, offset) = addresses[checked]
        guard other == root else { return None }
        start = offset - base
        checked += 1
        ptr = id
        s.nodes[i] = Literal(0UL)
      }
      Load(address, offset, 8) if address == ptr && ptr >= 0 => {
        guard words.get(start + offset.to_uint64()) is Some(value) else {
          return None
        }
        copies[id] = value
        s.nodes[i] = Literal(0UL)
      }
      Check(_, _, _, _) | Load(_, _, _) => return None
      _ => s.nodes[i] = map_inputs(n, resolve)
    }
  }
  guard checked == addresses.length() && !copies.is_empty() else { return None }
  let writes = s.writes.map(w => (w.0, resolve(w.1)))
  let body = compact({ ..s, writes, }, None, [], None)
  guard plan_cycle(body, true, checked=true) is Some(plan) else { return None }
  Some((body, plan))
}
