// SPDX-License-Identifier: MIT

///|
/// A plain write through a flat base, optional index and displacement. The only
/// permitted update to that register is the pre-decrement in PUSH.
priv struct Spill {
  base : Int32
  index : Int32
  scale : Int32
  displacement : UInt64
  masked : Bool
  advance : UInt64
  width : Int32
}

///|
fn spill(s : @ir.Step) -> Spill? {
  guard !s.barrier &&
    !s.branches &&
    s.event is None &&
    s.stores is [{ address: ptr, offset: 0, bytes: width, .. }] &&
    width is (1 | 2 | 4 | 8) else {
    return None
  }
  let mut operand = None
  for i, node in s.nodes {
    match node {
      Check(a, w, false, true) if w == width && ptr == @ir.SLOTS + i =>
        operand = Some(a)
      Literal(_) | CodeAddress(_) | Bin(_, _, _) => ()
      _ => return None
    }
  }
  guard operand is Some(a) else { return None }
  let input = before_address_mask(s, a)
  let (base, index, scale, displacement) = if input >= @ir.SLOTS &&
    s.nodes[input - @ir.SLOTS] is Bin(Sub, reg, k) &&
    reg == @ir.SP &&
    k >= @ir.SLOTS &&
    s.nodes[k - @ir.SLOTS] is Literal(d) &&
    d == width.to_uint64() {
    (reg, -1, 0, 0UL - d)
  } else {
    guard address_terms(s, input) is Some(terms) else { return None }
    terms
  }
  let mut advance = 0UL
  for (slot, value) in s.writes {
    if slot == @ir.PC {
      continue
    }
    guard index < 0 && slot == @ir.SP && base == slot && value == a else {
      return None
    }
    advance = displacement
  }
  // A pair of PE32 dword stores already has two cheap inlined
  // accesses. Reserve the range check for longer stack spills.
  if input != a && advance == 0UL {
    return None
  }
  Some({ base, index, scale, displacement, masked: input != a, advance, width, })
}

///|
/// The guard checks the entire span against a single page. The first
/// store still supplies the fault address. All values are read before
/// issuing writes, including the successive pre-PUSH stack pointers.
fn covered_stores(
  steps : Array[@ir.Step],
  start : Int32,
  group_fields : Bool,
) -> Fragment? {
  guard spill(steps[start]) is Some(first) else { return None }
  let mut shift = first.advance
  let mut low = 0
  let mut high = first.width
  let offsets = [0]
  for j = start + 1; j < steps.length(); j = j + 1 {
    let step = steps[j]
    if !first.masked &&
      between_fields(step) &&
      !step.writes.any(p => p.0 == first.base || p.0 == first.index) {
      continue
    }
    guard spill(step) is Some(next) &&
      next.base == first.base &&
      next.index == first.index &&
      next.masked == first.masked &&
      next.scale == first.scale else {
      break
    }
    let delta = (shift + next.displacement - first.displacement).reinterpret_as_int64()
    // A loop may span gaps between fields. Bound the signed distance
    // before narrowing it. Only the listed stores are ever issued.
    if delta >= 4096L ||
      delta <= -4096L ||
      (
        !group_fields &&
        (delta > high.to_int64() || delta < (low - next.width).to_int64())
      ) {
      break
    }
    let a = low.min(delta.to_int())
    let b = high.max(delta.to_int() + next.width)
    if b - a > 4096 {
      break
    }
    low = a
    high = b
    shift += next.advance
    // Only include intervening instructions once another store fits.
    while offsets.length() < j - start {
      offsets.push(0)
    }
    offsets.push(delta.to_int())
  }
  guard offsets.length() > (if first.masked { 2 } else { 1 }) else {
    return None
  }
  let end = start + offsets.length()
  let nodes : Array[@ir.Node] = [
    Literal(first.displacement + low.to_int64().reinterpret_as_uint64()),
    Bin(Add, @ir.SLOTS, first.base),
  ]
  let mut address = @ir.SLOTS + 1
  if first.index >= 0 {
    let mut index = first.index
    if first.scale != 0 {
      nodes.push(Literal(first.scale.to_uint64()))
      nodes.push(Bin(Shl, first.index, @ir.SLOTS + 2))
      index = @ir.SLOTS + 3
    }
    nodes.push(Bin(Add, address, index))
    address = @ir.SLOTS + nodes.length() - 1
  }
  if first.masked {
    // Check the lowest address after applying the guest's wrap. The
    // one-page guard rejects a group straddling either end of PE32.
    nodes.push(Literal(0xffffffffUL))
    nodes.push(Bin(And, address, @ir.SLOTS + nodes.length() - 1))
    address = @ir.SLOTS + nodes.length() - 1
  }
  let check = @ir.SLOTS + nodes.length()
  nodes.push(Check(address, high - low, false, true))
  let stores = []
  let values = FixedArray::makei(@ir.SLOTS, i => i)
  for i, offset in offsets {
    let step = steps[start + i]
    let delta = nodes.length()
    fn resolve(id : Int32) -> Int32 {
      if id >= @ir.SLOTS {
        id + delta
      } else {
        values[id]
      }
    }
    for n in step.nodes {
      nodes.push(
        if n is Check(_, _, _, _) {
          Literal(0UL)
        } else {
          map_inputs(n, resolve)
        },
      )
    }
    for store in step.stores {
      stores.push(@ir.Store::{
        ..store,
        address: check,
        offset: offset - low,
        value: resolve(store.value),
      })
    }
    commit_versions(values, step, resolve)
  }
  let step = compact(
    {
      ..steps[end - 1],
      pc: steps[start].pc,
      nodes,
      writes: changed_versions(values),
      stores,
    },
    None,
    [],
    None,
  )
  Some({
    start,
    end,
    step,
    single_page: [],
    grouped_reads: false,
    grouped_stores: true,
  })
}
