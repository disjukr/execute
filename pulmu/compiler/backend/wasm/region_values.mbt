// SPDX-License-Identifier: MIT

///|
/// The current consumer needs four interleaved dwords in one
/// store-free x87 stage. Reject unrelated scalar users before
/// allocating SSA copies. fp_read_pairs proves the exact layout.
fn paired_fields(blocks : Array[@cfg.Block]) -> Map[UInt64, Bool]? {
  guard blocks.length() >= 2 && blocks.length() <= 64 else { return None }
  let sites = Map([])
  let pending = []
  let mut groups = 0
  let mut count = 0
  for block in blocks {
    count += block.steps.length()
    guard count <= 512 else { return None }
    let before = sites.length()
    pending.clear()
    for step in block.steps {
      if step.x87 is None || !step.stores.is_empty() {
        pending.clear()
        continue
      }
      for node in step.nodes {
        if node is Check(a, 4, false, false) &&
          private_field(step.nodes, a) is Some((base, _)) &&
          base != @ir.SP {
          pending.push(step.pc)
          if pending.length() == 4 {
            for pc in pending {
              sites[pc] = true
            }
          } else if pending.length() > 4 {
            sites[step.pc] = true
          }
          guard sites.length() <= 128 else { return None }
        }
      }
    }
    if sites.length() > before {
      groups += 1
    }
  }
  if groups >= 2 {
    Some(sites)
  } else {
    None
  }
}

///|
/// A number identifies the same effective address on every incoming
/// path. Only consume a copy after the actual emitting arm captured it.
/// An alternative lowering may have kept the earlier operation scalar.
priv struct RegionValues {
  uses : Map[UInt64, @optimize.RegionAccess]
  saved : FixedArray[Bool]
  // Index of a successful low-page proof and its full byte range.
  ranges : FixedArray[(Int32, Int32)?]
  mut addresses : Int32
  mut reads : Int32
  mut guards : Int32
}

///|
fn region_values(plan : @optimize.RegionPlan?) -> RegionValues? {
  guard plan is Some({ fields: Some(uses), .. }) else { return None }
  Some({
    uses,
    saved: FixedArray::make(@optimize.REGION_COPIES, false),
    ranges: FixedArray::make(@optimize.REGION_COPIES, None),
    addresses: 0,
    reads: 0,
    guards: 0,
  })
}

///|
fn Code::reuse_address(c : Code, state : RegionValues?, pc : UInt64) -> Bool {
  guard state is Some(v) &&
    v.uses.get(pc) is Some({ slot, capture: false, .. }) &&
    v.saved[slot] else {
    return false
  }
  c.get(ADDRESS_COPY + slot)
  v.addresses += 1
  true
}

///|
fn Code::save_address(c : Code, state : RegionValues?, pc : UInt64) -> Unit {
  if state is Some(v) && v.uses.get(pc) is Some({ slot, capture: true, .. }) {
    c.tee(ADDRESS_COPY + slot)
    v.saved[slot] = true
  }
}

///|
/// The first probe's zero sentinel invalidates both pointers.
/// Only raw, successfully loaded bits are saved. The consumer still
/// performs its own arithmetic, precision guards and x87 state updates.
fn Code::save_range(
  c : Code,
  v : RegionValues,
  pointer : Int32,
  group : Int32,
  extent : Int32,
  slot : Int32,
  leader : Int32,
) -> Int32 {
  let first = if leader >= 0 {
    leader
  } else {
    if group == 0 {
      c.value(pointer)
    } else {
      c.lit(0UL)
      c.value(pointer + group)
      c.value(pointer)
      c.raw(b"\x50\x1b")
    }
    c.set(RANGE_COPY + slot)
    slot
  }
  v.ranges[slot] = Some((first, extent))
  first
}

///|
/// Replace one complete probe only when every field came from the
/// same successful private range on all incoming paths. A dropped
/// lease, a split stack or any overlapping physical alias takes the
/// existing checked scalar arm for both ranges.
fn Code::reuse_range(
  c : Code,
  v : RegionValues,
  group : Int32,
  loads : Map[Int32, (Int32, Int32, Int32)],
  values : Array[@optimize.SingleValue],
) -> Bool {
  let mut source = -1
  let mut width = 0
  let mut low = 4096
  let mut high = 0
  let mut count = 0
  for i, (g, _, _) in loads {
    if g != group {
      continue
    }
    guard values[i] is Memory(step, _, _) &&
      v.uses.get(step.pc) is Some({ slot, proof, capture: false, }) &&
      v.saved[slot] &&
      v.ranges[slot] is Some((leader, size)) &&
      (source < 0 || source == leader) else {
      return false
    }
    match proof {
      Recheck => return false
      Unchanged => ()
      StackRange(lo, hi) => {
        low = low.min(lo)
        high = high.max(hi)
      }
    }
    source = leader
    width = size
    count += 1
  }
  guard count >= 2 else { return false }
  c.get(RANGE_COPY + source)
  c.raw(b"\x50\x0d\x00")
  if high > 0 {
    // [a,a+n) intersects [b+lo,b+hi) iff the unsigned distance
    // a-(b+lo)+(n-1) is less than hi-lo+n-1. Both bases came from
    // single-page proofs, including their last byte.
    c.get(RANGE_COPY + source)
    c.field_pointer()
    c.op(0x7d)
    c.lit((width - 1 - low).to_int64().reinterpret_as_uint64())
    c.op(0x7c)
    c.lit((high - low + width - 1).to_uint64())
    c.raw(b"\x54\x0d\x00")
    v.guards += 1
  } else {
    c.with_index(0x23, c.epoch_global.to_int())
    c.raw(b"\x45\x0d\x00")
  }
  c.get(RANGE_COPY + source)
  v.reads += count
  true
}
