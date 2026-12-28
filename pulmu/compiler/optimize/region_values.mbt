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
/// A matching virtual address alone only authorizes Recheck.
/// A stack write needs a physical comparison on the leased arm.
#derive(Eq)
pub(all) enum ReadProof {
  Recheck
  Unchanged
  StackRange(Int32, Int32)
}

///|
pub(all) struct RegionAccess {
  slot : Int32
  capture : Bool
  proof : ReadProof
}

///|
priv struct AvailableField {
  pc : UInt64
  block : Int32
  proof : ReadProof
}

///|
/// Even two different virtual pages can name one physical page.
/// Equal affine bases give a conservative test in the invariant
/// page offset. Check both directions, including wrapped offsets.
fn FieldAddress::disjoint(
  a : FieldAddress,
  b : FieldAddress,
  bytes : Int32,
) -> Bool {
  a.base == b.base &&
  a.index == b.index &&
  a.scale == b.scale &&
  a.mask == b.mask &&
  a.segment == b.segment &&
  ((a.displacement - b.displacement) & 4095UL) >= bytes.to_uint64() &&
  ((b.displacement - a.displacement) & 4095UL) >= 4UL
}

///|
/// Walk only intervening stores. At most eight live copies reach
/// generated code. Keep an unavailable read's address number intact.
fn ValueNumbers::write_field(
  v : ValueNumbers,
  item : RegionStep,
  step : @ir.Step,
  store : @ir.Store,
  stack : ((@ir.Step, Int32, Int32) -> Int32?)?,
  available : Map[FieldAddress, AvailableField],
) -> Unit {
  let span = match stack {
    Some(resolve) => word_store(step, store, resolve)
    None => None
  }
  let dst = if span is None &&
    store.address >= @ir.SLOTS &&
    step.nodes[store.address - @ir.SLOTS] is Check(a, _, _, true) {
    v
    .field(item, step, a)
    .map(field => {
      ..field,
      displacement: (field.displacement + store.offset.to_uint64()) & field.mask,
    })
  } else {
    None
  }
  for address, origin in available {
    if origin.proof is Recheck ||
      (dst is Some(other) && address.disjoint(other, store.bytes)) {
      continue
    }
    let proof = match span {
      Some(at) => {
        let end = at + store.bytes
        origin.proof.join(StackRange(at, end))
      }
      None => ReadProof::Recheck
    }
    available[address] = { ..origin, proof, }
  }
}

///|
/// All paths reaching a use must agree about the range's origin.
/// Different intervening writes can share a guard for their union.
/// An ambiguous store kills the read proof, preserving the address.
fn ReadProof::join(a : ReadProof, b : ReadProof) -> ReadProof {
  match (a, b) {
    (Recheck, _) | (_, Recheck) => Recheck
    (Unchanged, _) => b
    (_, Unchanged) => a
    (StackRange(l, h), StackRange(x, y)) => StackRange(l.min(x), h.max(y))
  }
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
    let mut proof = field.proof
    if parents.all(p => {
        if defined.get(p) is Some(arm) &&
          arm.get(address) is Some(other) &&
          other.pc == field.pc &&
          other.block == field.block {
          proof = proof.join(other.proof)
          true
        } else {
          false
        }
      }) {
      common[address] = { ..field, proof, }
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
  stack : ((@ir.Step, Int32, Int32) -> Int32?)?,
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
                    uses[origin.pc] = { slot, capture: true, proof: Recheck, }
                    slot
                  }
                  _ => continue
                }
                if !(origin.proof is Recheck) {
                  uses[origin.pc] = { slot, capture: true, proof: Unchanged, }
                }
                uses[original.pc] = {
                  slot,
                  capture: false,
                  proof: origin.proof,
                }
              }
              Some(_) => ()
              None =>
                available[address] = {
                  pc: original.pc,
                  block,
                  proof: Unchanged,
                }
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
      // A grouped store's actual effect can cover several guest
      // writes. Use the checked width and offset from the emitted IR.
      if !available.is_empty() && !s.stores.is_empty() {
        let effect = if item.after.retired == item.before.retired + 1 {
          blocks[block].steps[item.before.retired]
        } else {
          s
        }
        for store in effect.stores {
          v.write_field(item, effect, store, stack, available)
        }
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
