// SPDX-License-Identifier: MIT

///|
/// A straight-line fragment with both loads and stores on one record.
/// It is valid only inside a single exclusive lease on the entire span.
pub(all) struct Mixed {
  step : @ir.Step
  base : Int32
  low : UInt64
  extent : Int32
  forwarded : Int32
  reused : Int32
  stride : Int32
  rights : Int32
  alignment : Int32
  removed : Int32
  repeats : Bool
}

///|
/// Prove a full-width base plus constant displacement using the renamed
/// operands. This handles stack adjustments and rejects truncations,
/// scaled indices, segment bases and addresses loaded from memory.
fn Values::relative(v : Values, address : Int32) -> (Int32, Int32)? {
  let mut id = address
  let mut delta = 0UL
  while id >= @ir.SLOTS {
    match v.nodes[id - @ir.SLOTS] {
      Bin(Add, a, b) if v.constant(a) is Some(k) => {
        delta += k
        id = b
      }
      Bin(Add, a, b) if v.constant(b) is Some(k) => {
        delta += k
        id = a
      }
      Bin(Sub, a, b) if v.constant(b) is Some(k) => {
        delta -= k
        id = a
      }
      _ => return None
    }
  }
  guard id < @ir.PC && delta + 4095UL < 8191UL else { return None }
  Some((id, delta.to_int()))
}

///|
/// A proof failure is local to the original steps, not the profile.
/// In particular an overlap is different from two unrelated bases.
pub(all) enum MixedSkip {
  Shape
  Barrier
  Address
  Extent
  Access
  Overlap
  Effect
}

///|
/// Delay the physical stores until all register values are known.
/// A later load may use a fully covering older store. A partial overlap
/// needs ordinary instruction order and rejects this plan. Keep every
/// store and its original width, including writes to the same field.
pub fn mixed_block(steps : Array[@ir.Step]) -> Result[Mixed, MixedSkip] {
  record_block(steps, false)
}

///|
/// Consecutive trips cover disjoint records. The new cursor must equal
/// the old one plus a fixed full-width displacement after SSA renaming.
/// Branch prediction can choose this path but never proves a trip count.
pub fn array_loop(steps : Array[@ir.Step]) -> Result[Mixed, MixedSkip] {
  record_block(steps, true)
}

///|
fn record_block(
  steps : Array[@ir.Step],
  stream : Bool,
  path~ : Bool = false,
) -> Result[Mixed, MixedSkip] {
  guard steps.length() >= 2 && steps.length() <= 24 else { return Err(Shape) }
  let writes = steps.any(s => !s.stores.is_empty())
  let loads = steps.any(s => s.nodes.any(n => n is Load(_, _, _)))
  guard (writes && (loads || path)) || (stream && (writes || loads)) else {
    return Err(Shape)
  }
  let mut scratch = 0
  for i, s in steps {
    guard !s.barrier &&
      s.event is None &&
      (path || !s.branches || i + 1 == steps.length()) else {
      return Err(Barrier)
    }
    scratch = scratch.max(s.nodes.length())
  }
  let args = FixedArray::makei(@ir.SLOTS, i => i)
  let ids = FixedArray::make(@ir.SLOTS + scratch, 0)
  let v : Values = {
    nodes: [],
    seen: Map([]),
    facts: [],
    inputs: FixedArray::make(@ir.SLOTS, any_bits),
  }
  let offsets : Map[Int32, (Int32, Int32, Bool)] = Map([])
  let reads : Map[(Int32, Int32), Int32] = Map([])
  let stores : Array[@ir.Store] = []
  let mut base = -1
  let mut low = 4096
  let mut high = -4096
  let mut forwarded = 0
  let mut reused = 0
  let mut rights = loads.to_int() | (writes.to_int() << 1)
  fn resolve(id : Int32) -> Int32 {
    if id < @ir.SLOTS {
      args[id]
    } else {
      ids[id]
    }
  }
  for position, s in steps {
    for i, node in s.nodes {
      let n = map_inputs(node, resolve)
      ids[@ir.SLOTS + i] = match n {
        Check(a, 1 | 2 | 4 | 8 as width, false, write) => {
          rights = rights | (if write { 2 } else { 1 })
          guard v.relative(a) is Some((reg, d)) && (base == -1 || base == reg) else {
            return Err(Address)
          }
          base = reg
          low = low.min(d)
          high = high.max(d + width)
          guard high - low <= 4096 else { return Err(Extent) }
          let ptr = v.add(n)
          offsets[ptr] = (d, width, write)
          ptr
        }
        Load(ptr, offset, 1 | 2 | 4 | 8 as width) => {
          guard offsets.get(ptr) is Some((d, span, _)) &&
            offset >= 0 &&
            offset + width <= span else {
            return Err(Access)
          }
          let at = d + offset
          let mut source = None
          for j = stores.length() - 1; j >= 0; j = j - 1 {
            let store = stores[j]
            let start = offsets[store.address].0 + store.offset
            if at >= start + store.bytes || at + width <= start {
              continue
            }
            guard at >= start && at + width <= start + store.bytes else {
              return Err(Overlap)
            }
            let mut id = store.value
            if at != start {
              let shift = v.add(Literal(((at - start) * 8).to_uint64()))
              id = v.fold(Bin(Shr, id, shift))
            }
            if width != 8 {
              let mask = v.add(Literal(@ir.mask(width * 8)))
              id = v.fold(Bin(And, id, mask))
            }
            source = Some(id)
            break
          }
          if source is Some(value) {
            forwarded += 1
            value
          } else if reads.get((at, width)) is Some(value) {
            reused += 1
            value
          } else {
            let value = v.add(n)
            reads[(at, width)] = value
            value
          }
        }
        _ if pure_integer(n) => v.fold(n)
        _ => return Err(Effect)
      }
    }
    for store in s.stores {
      let ptr = resolve(store.address)
      guard store.bytes is (1 | 2 | 4 | 8) &&
        offsets.get(ptr) is Some((_, span, true)) &&
        store.offset >= 0 &&
        store.offset + store.bytes <= span else {
        return Err(Access)
      }
      stores.push({ ..store, address: ptr, value: resolve(store.value), })
    }
    commit_versions(args, s, resolve)
    if path && position + 1 < steps.length() {
      let pc = args[@ir.PC]
      guard pc >= @ir.SLOTS &&
        v.nodes[pc - @ir.SLOTS] is CodeAddress(dest) &&
        dest == steps[position + 1].pc else {
        return Err(Barrier)
      }
    }
  }
  guard base >= 0 && (stream || offsets.length() >= 2) else {
    return Err(Shape)
  }
  let stride = if stream {
    guard v.relative(args[base]) is Some((source, delta)) &&
      source == base &&
      delta != 0 else {
      return Err(Address)
    }
    let distance = if delta < 0 { -delta } else { delta }
    guard distance >= high - low && distance <= 256 else { return Err(Extent) }
    delta
  } else {
    0
  }
  let repeats = path &&
    @cfg.targets(steps[steps.length() - 1]).contains(steps[0].pc) &&
    v.relative(args[base]) == Some((base, 0))
  // All displacements are now known. Move every surviving access
  // onto one check so the backend can encode the offsets directly
  // in load/store instructions. Remove unused address expressions.
  let nodes : Array[@ir.Node] = []
  let displacement = low.to_int64().reinterpret_as_uint64()
  let extent = high - low
  let address = if displacement == 0UL {
    base
  } else {
    nodes.push(Literal(displacement))
    nodes.push(Bin(Add, @ir.SLOTS, base))
    @ir.SLOTS + 1
  }
  let first = @ir.SLOTS + nodes.length()
  nodes.push(Check(address, extent, false, writes))
  let mapped = FixedArray::make(v.nodes.length(), first)
  fn remap(id : Int32) -> Int32 {
    if id < @ir.SLOTS {
      id
    } else {
      mapped[id - @ir.SLOTS]
    }
  }
  for i, n in v.nodes {
    if n is Check(_, _, _, _) {
      continue
    }
    mapped[i] = @ir.SLOTS + nodes.length()
    if n is Load(ptr, off, width) {
      nodes.push(Load(first, offsets[ptr].0 - low + off, width))
    } else {
      nodes.push(map_inputs(n, remap))
    }
  }
  let writes = stores.map(s => {
    ..s,
    address: first,
    offset: offsets[s.address].0 - low + s.offset,
    value: remap(s.value),
  })
  let committed = if path { remaining_stores(writes) } else { writes }
  let step = compact(
    {
      ..steps[steps.length() - 1],
      pc: steps[0].pc,
      writes: changed_versions(args).map(p => (p.0, remap(p.1))),
      nodes,
      stores: committed,
    },
    None,
    [],
    None,
  )
  // A stride divisible by every width preserves the first alignment.
  // Packed records and odd strides still work with unaligned Wasm ops.
  let mut alignment = 1
  if stream {
    for _, (delta, width, _) in offsets {
      if (((delta - low) | stride) & (width - 1)) != 0 {
        alignment = 1
        break
      }
      alignment = alignment.max(width)
    }
  }
  Ok({
    step,
    base,
    low: displacement,
    extent,
    forwarded,
    reused,
    stride,
    rights,
    alignment,
    removed: stores.length() - committed.length(),
    repeats,
  })
}
