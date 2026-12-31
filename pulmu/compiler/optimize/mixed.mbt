// SPDX-License-Identifier: MIT

///|
/// A straight-line fragment on one record. Writers require an exclusive
/// lease on its entire span. Readers can validate a generation instead.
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
/// Recover a base plus displacement after renaming. The private PE32
/// emitter masks the lowest byte address and guards the entire span
/// against a page crossing (including wrap through zero). Thus inner
/// dword masks on additions preserve the same offsets. Prove that the
/// original effective address itself cannot contain a high half first.
/// Full-width and strided plans must still reject truncation.
fn Values::relative(
  v : Values,
  address : Int32,
  private32~ : Bool = false,
) -> (Int32, Int32)? {
  if private32 && v.bits(address).may > 0xffffffffUL {
    return None
  }
  let mut id = address
  let mut delta = 0UL
  while id >= @ir.SLOTS {
    match v.nodes[id - @ir.SLOTS] {
      Bin(And, a, b) if private32 && v.constant(b) == Some(0xffffffffUL) =>
        id = a
      Bin(And, a, b) if private32 && v.constant(a) == Some(0xffffffffUL) =>
        id = b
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
  if private32 {
    delta = delta.to_int().to_int64().reinterpret_as_uint64()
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
  fields~ : Bool = false,
  private32~ : Bool = false,
  stack~ : ((@ir.Step, Int32, Int32) -> Int32?)? = None,
) -> Result[Mixed, MixedSkip] {
  guard steps.length() >= 2 && steps.length() <= 24 else { return Err(Shape) }
  let writes = steps.any(s => !s.stores.is_empty())
  let loads = steps.any(s => s.nodes.any(n => n is Load(_, _, _)))
  guard (writes && (loads || path)) || ((stream || fields) && (writes || loads)) else {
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
          // A proved range can also cover a moving, truncated ESP.
          // Project the original operand at this instruction, before
          // renaming away its base. Only a private span uses this arm.
          let projection = match (stack, node) {
            (Some(project), Check(id, _, _, _)) =>
              project(s, id, width).map(d => (@ir.SP, d))
            _ => v.relative(a, private32~)
          }
          guard projection is Some((reg, d)) && (base == -1 || base == reg) else {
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
        TrapIf(_, 18) if path => v.add(n)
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
  let committed = if path || private32 || stack is Some(_) {
    remaining_stores(writes)
  } else {
    writes
  }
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
  // Use conservative Wasm hints for packed fields and odd strides.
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

///|
/// An optional fast path between two existing fragment boundaries.
/// The original fragments remain executable from the same first PC.
pub(all) struct RecordGroup {
  plan : Mixed
  first : Int32
  last : Int32
  checks : Int32
}

///|
/// Private baselines permit both reads and writes under one low-page
/// guard. The profiled path uses the ordinary full-width stripe proof.
pub fn private_record32(
  steps : Array[@ir.Step],
  parts : Array[Fragment],
) -> RecordGroup? {
  record_group(steps, parts, true, true)
}

///|
/// An invariant record can reuse its host pointer until the next
/// publication boundary. Check the complete trip and reject any
/// change of the address register at the backedge.
pub fn invariant_record32(steps : Array[@ir.Step]) -> (Mixed, Int32)? {
  guard steps.length() >= 3 && steps.length() <= 24 else { return None }
  let mut checks = 0
  for step in steps {
    guard step.x87 is None && !step.barrier && step.event is None else {
      return None
    }
    for node in step.nodes {
      if node is Check(_, _, _, _) {
        checks += 1
      }
    }
  }
  guard checks >= 2 &&
    record_block(steps, false, fields=true, private32=true) is Ok(plan) &&
    !plan.step.writes.any(w => w.0 == plan.base) else {
    return None
  }
  Some((plan, checks))
}

///|
/// After promotion, try the checked-address proof on the remaining single-
/// direction accesses, or on a section ending before a second base.
/// Work only on an integer schedule with no cross-fragment vector group.
pub fn profiled_record(
  steps : Array[@ir.Step],
  parts : Array[Fragment],
  single_direction~ : Bool,
) -> RecordGroup? {
  record_group(steps, parts, single_direction, false)
}

///|
fn record_group(
  steps : Array[@ir.Step],
  parts : Array[Fragment],
  single_direction : Bool,
  private32 : Bool,
) -> RecordGroup? {
  guard steps.length() <= 48 else { return None }
  let checked : Array[(Int32, Int32)] = []
  let mut total = 0
  for i, part in parts {
    let before = total
    for n in part.step.nodes {
      match n {
        Check(_, _, _, _) => total += 1
        Load(_, _, _) => ()
        _ if pure_integer(n) => ()
        _ => return None
      }
    }
    if total > before {
      checked.push((i, total))
    }
  }
  // Adjacent loads and spills may already have one check in baseline SSA.
  guard total >= 2 else { return None }
  if single_direction &&
    record_block(steps, false, fields=true, private32~) is Ok(plan) &&
    (private32 || plan.rights is (1 | 2)) {
    return Some({ plan, first: 0, last: parts.length() - 1, checks: total, })
  }
  // A failing base, extent or overlap proof is common. Bound the number
  // of shorter proofs and prefer sections with the most checked fragments.
  guard parts.length() >= 3 else { return None }
  let mut attempts = 0
  for width = checked.length().min(5); width >= 2; width = width - 1 {
    for start = 0; start + width <= checked.length(); start = start + 1 {
      let first = checked[start].0
      let (last, end_checks) = checked[start + width - 1]
      let low = parts[first].start
      let high = parts[last].end
      if (low == 0 && high == steps.length()) || high - low > 24 {
        continue
      }
      attempts += 1
      let group = steps[low:high].to_owned()
      if record_block(group, false, fields=true, private32~) is Ok(plan) {
        let before = if start == 0 { 0 } else { checked[start - 1].1 }
        return Some({ plan, first, last, checks: end_checks - before, })
      }
      if attempts >= 6 {
        return None
      }
    }
  }
  None
}

///|
/// Every access here has one common checked base. All loads were
/// either forwarded or scheduled before commitment. An earlier write
/// is unobservable only when all its bytes are covered before the
/// exclusive stripe is released. Partial survivors keep their width.
fn remaining_stores(stores : Array[@ir.Store]) -> Array[@ir.Store] {
  let kept = []
  for i, first in stores {
    let mut covered = 0
    for j in (i + 1)..<stores.length() {
      let other = stores[j]
      let start = first.offset.max(other.offset)
      let end = (first.offset + first.bytes).min(other.offset + other.bytes)
      if start < end {
        covered = covered |
          (((1 << (end - start)) - 1) << (start - first.offset))
      }
    }
    if covered != (1 << first.bytes) - 1 {
      kept.push(first)
    }
  }
  kept
}

///|
/// Check intermediate PCs before forwarding stores across block boundaries.
pub fn mixed_path(steps : Array[@ir.Step]) -> Result[Mixed, MixedSkip] {
  record_block(steps, false, path=true)
}
