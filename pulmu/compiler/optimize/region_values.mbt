// SPDX-License-Identifier: MIT

///|
/// Architectural slots and existing SSA definitions keep their original
/// numbers. Intern only expressions needed to name a field or its base.
/// Truncations, extensions, operation widths and relocated literals stay
/// in the key. Distinct reads always get distinct numbers.
priv struct ValueNumbers {
  names : Map[Int32, Int32]
  expressions : Map[@ir.Node, Int32]
  first : Int32
}

///|
fn ValueNumbers::name(v : ValueNumbers, id : Int32) -> Int32 {
  v.names.get(id).unwrap_or(id)
}

///|
fn ValueNumbers::number(
  v : ValueNumbers,
  item : RegionStep,
  id : Int32,
  depth : Int32,
) -> Int32 {
  let version = item.value(id)
  if id < @ir.SLOTS || depth == 0 || v.expressions.length() >= 256 {
    return v.name(version)
  }
  let n = item.step.nodes[id - @ir.SLOTS]
  guard n is (Literal(_) | CodeAddress(_) | Bin(_, _, _) | SignExtend(_, _)) else {
    return version
  }
  let n = map_inputs(n, input => v.number(item, input, depth - 1))
  let key = match n {
    Bin(op, x, y) if x > y && op is (Add | Mul | And | Or | Xor | Eq) =>
      @ir.Node::Bin(op, y, x)
    _ => n
  }
  if v.expressions.get(key) is Some(existing) {
    return existing
  }
  let result = v.first + v.expressions.length()
  v.expressions[key] = result
  result
}

///|
/// Only merge a phi after every incoming value agrees. An unvisited
/// backedge still has its own number. Never propagate an alternate
/// retirement's register assignments through its ordinary successor.
fn ValueNumbers::enter(v : ValueNumbers, g : RegionGraph, head : Point) -> Unit {
  for slot in 0..<@ir.PC {
    let id = head.slots[slot]
    if g.phis.get(id) is Some(phi) && phi.args is [first, ..] {
      let name = v.name(first)
      if phi.args.all(arg => v.name(arg) == name) {
        v.names[id] = name
      }
    }
  }
}

///|
/// Normalize just the effective address, not its permission or contents.
/// Independent segment and index values are not interchangeable. Use
/// modular displacement only for a mask explicitly present in the IR.
#derive(Eq, Hash)
priv struct FieldAddress {
  segment : Int32
  base : Int32
  index : Int32
  scale : Int32
  displacement : UInt64
  mask : UInt64
}

///|
fn ValueNumbers::field(
  v : ValueNumbers,
  item : RegionStep,
  step : @ir.Step,
  addr : Int32,
) -> FieldAddress? {
  guard single_terms(step, addr) is Some((seg, base, index, scale, d, mask)) else {
    return None
  }
  guard base != @ir.SP && index != @ir.SP else { return None }
  let left = v.name(item.value(base))
  let right = if index < 0 { -1 } else { v.name(item.value(index)) }
  let swap = right >= 0 && scale == 0 && left > right
  Some({
    segment: if seg < 0 {
      -1
    } else {
      item.value(seg)
    },
    base: if swap {
      right
    } else {
      left
    },
    index: if swap {
      left
    } else {
      right
    },
    scale,
    displacement: d & mask,
    mask,
  })
}

///|
pub const REGION_COPIES = 8

///|
pub(all) struct RegionAccess {
  slot : Int32
  capture : Bool
}

///|
#derive(Eq)
priv struct AvailableField {
  pc : UInt64
  block : Int32
}

///|
/// Intersect on the producer, not just the value. A register that
/// holds a copy on one incoming edge need not exist on the other.
fn RegionGraph::available_fields(
  g : RegionGraph,
  block : Int32,
  defined : Map[Int32, Map[FieldAddress, AvailableField]],
) -> Map[FieldAddress, AvailableField] {
  let parents = g.pred[block]
  guard parents is [first, ..] && defined.get(first) is Some(fields) else {
    return Map([])
  }
  if parents.length() == 1 {
    return fields.copy()
  }
  let common = Map([])
  for address, field in fields {
    if parents.all(p => {
        defined.get(p) is Some(arm) && arm.get(address) == Some(field)
      }) {
      common[address] = field
    }
  }
  common
}

///|
/// Reuse the graph and its verified instruction boundaries. Bound
/// searches independently of the size of the instruction DAG. A
/// duplicate PC in overlapping streams cannot identify a unique use.
fn RegionGraph::repeated_fields(
  g : RegionGraph,
  candidates : Map[UInt64, Bool],
  blocks : Array[@cfg.Block],
) -> Map[UInt64, RegionAccess]? {
  guard blocks.length() >= 2 && blocks.length() <= 64 else { return None }
  guard candidates.length() >= 2 && candidates.length() <= 128 else {
    return None
  }
  let v : ValueNumbers = {
    names: Map([]),
    expressions: Map([]),
    first: g.count,
  }
  let defined = Map([])
  let sites = Map([])
  let uses : Map[UInt64, RegionAccess] = Map([])
  let mut next = 0
  for block in g.order {
    if block == blocks.length() {
      continue
    }
    let body = g.code[block]
    v.enter(g, body[0].before)
    let available = g.available_fields(block, defined)
    for item in body {
      let s = item.step
      if item.before.retired + 1 == item.after.retired &&
        !s.barrier &&
        s.event is None {
        let original = blocks[block].steps[item.before.retired]
        if candidates.contains(original.pc) && original.stores.is_empty() {
          for node in original.nodes {
            guard node is Check(a, 4, false, false) &&
              v.field(item, original, a) is Some(address) else {
              continue
            }
            guard !sites.contains(original.pc) else { return None }
            sites[original.pc] = true
            match available.get(address) {
              Some(origin) if origin.block != block => {
                let slot = match uses.get(origin.pc) {
                  Some(saved) if saved.capture => saved.slot
                  None if next < REGION_COPIES => {
                    let slot = next
                    next += 1
                    uses[origin.pc] = { slot, capture: true, }
                    slot
                  }
                  _ => continue
                }
                uses[original.pc] = { slot, capture: false, }
              }
              Some(_) => ()
              None => available[address] = { pc: original.pc, block, }
            }
          }
        }
      }
      if s.nodes.any(n => {
          n is SkipIfZero(_, _) ||
          (n is CommitIf(_, writes) && writes.any(w => w.0 < @ir.PC))
        }) {
        return None
      }
      if s.barrier ||
        s.event is Some(_) ||
        s.nodes.any(n => n is Assist(_, _, _, _, _, _, _)) {
        available.clear()
        continue
      }
      for (slot, id) in s.writes {
        if slot < @ir.PC {
          v.names[item.after.slots[slot]] = v.number(item, id, 5)
        }
      }
    }
    defined[block] = available
  }
  if next > 0 {
    Some(uses)
  } else {
    None
  }
}
