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
  mut addresses : Int32
}

///|
fn region_values(plan : @optimize.RegionPlan?) -> RegionValues? {
  guard plan is Some({ fields: Some(uses), .. }) else { return None }
  Some({
    uses,
    saved: FixedArray::make(@optimize.REGION_COPIES, false),
    addresses: 0,
  })
}

///|
fn Code::reuse_address(c : Code, state : RegionValues?, pc : UInt64) -> Bool {
  guard state is Some(v) &&
    v.uses.get(pc) is Some({ slot, capture: false, }) &&
    v.saved[slot] else {
    return false
  }
  c.get(ADDRESS_COPY + slot)
  v.addresses += 1
  true
}

///|
fn Code::save_address(c : Code, state : RegionValues?, pc : UInt64) -> Unit {
  if state is Some(v) && v.uses.get(pc) is Some({ slot, capture: true, }) {
    c.tee(ADDRESS_COPY + slot)
    v.saved[slot] = true
  }
}
