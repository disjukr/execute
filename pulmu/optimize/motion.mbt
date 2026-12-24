// SPDX-License-Identifier: MIT

///|
/// The temporaries in each fragment have overlapping IDs. Reserve a
/// separate range for expressions that stay live across the back edge.
pub(all) struct Motion {
  base : Int32
  initial : Array[@ir.Node]
  remap : Array[FixedArray[Int32]]
}

///|
/// Only total, side-effect-free integer operations can be speculated.
/// In particular, a stable address proves nothing about the contents,
/// permissions or physical mapping of the page on the next iteration.
pub fn loop_invariants(
  parts : Array[Fragment],
  compact~ : Bool = false,
) -> Motion? {
  let changed = FixedArray::make(@ir.SLOTS, false)
  changed[@ir.PC] = true
  let mut base = @ir.SLOTS
  for part in parts {
    if @ir.SLOTS + part.step.nodes.length() > base {
      base = @ir.SLOTS + part.step.nodes.length()
    }
    for (id, _) in part.step.writes {
      changed[id] = true
    }
  }
  let initial = []
  let remap = []
  let seen : Map[@ir.Node, Int32] = Map([])
  let mut useful = false
  for part in parts {
    let renamed = FixedArray::make(part.step.nodes.length(), 0)
    remap.push(renamed)
    let mut stable = true
    fn rename(id : Int32) -> Int32 {
      if id < @ir.SLOTS {
        if changed[id] {
          stable = false
        }
        return id
      }
      let other = renamed[id - @ir.SLOTS]
      if other == 0 {
        stable = false
      }
      other
    }
    for i, node in part.step.nodes {
      if !(node
        is (Literal(_)
        | CodeAddress(_)
        | Bin(_, _, _)
        | Select(_, _, _)
        | EvenParity(_)
        | Auxiliary(_, _, _)
        | Overflow(_, _, _, _, _)
        | Bit(_, _)
        | Count(_, _)
        | ByteSwap(_, _)
        | Carry(_, _, _, _)
        | Borrow(_, _, _))) {
        continue
      }
      stable = true
      let value = map_inputs(node, rename)
      if !stable {
        continue
      }
      if seen.get(value) is Some(other) {
        renamed[i] = other
      } else {
        let id = base + initial.length()
        initial.push(value)
        seen[value] = id
        renamed[i] = id
      }
      // Compact fragments already materialize code addresses at each
      // use. A lone fallthrough PC cannot repay a separate preheader.
      if !(node is Literal(_)) && !(compact && node is CodeAddress(_)) {
        useful = true
      }
    }
  }
  if useful {
    Some({ base, initial, remap, })
  } else {
    None
  }
}
