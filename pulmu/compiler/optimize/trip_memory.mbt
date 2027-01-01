// SPDX-License-Identifier: MIT

///|
/// Hoist invariant addresses and translations. Reload guest data on
/// every iteration, even through an invariant pointer.
fn trip_constants(s : @ir.Step) -> FixedArray[Bool] {
  let fixed = FixedArray::make(@ir.SLOTS + s.nodes.length(), false)
  for i in 0..<8 {
    fixed[i] = true
  }
  for (slot, _) in s.writes {
    fixed[slot] = false
  }
  for i, node in s.nodes {
    if node is Load(_, _, _) {
      continue
    }
    let mut pinned = true
    node.each_input(id => if !fixed[id] { pinned = false })
    fixed[@ir.SLOTS + i] = pinned
  }
  fixed
}

///|
/// A dword probe can cover neighbours with the same affine address
/// modulo 2^32. Only single_page groups share a contiguous translation.
/// Other members can fall on a different physical page. Always retain
/// a separate SSA pointer for each operand in program order.
pub(all) struct TripProbe {
  anchor : Int32
  delta : Int32
  low : Int32
  high : Int32
  single_page : Bool
  // On the anchor this includes every user of its translation.
  // On a separate page each member checks its own access.
  writes : Bool
}

///|
fn trip_probes(
  s : @ir.Step,
  fixed : FixedArray[Bool],
  separate~ : Bool = false,
) -> Map[Int32, TripProbe] {
  let forms : Array[Linear?] = Array::makei(@ir.SLOTS, i => {
    if i < 8 {
      Some({ row: Row::register(i), narrow: false, masked: false, })
    } else {
      None
    }
  })
  // PE32 has eight input GPRs. Use the spare coefficients as
  // independent symbols for loaded bases, one per SSA load. Even
  // repeated loads of a single address can see different stores.
  let mut symbol = 8
  let groups : Array[(Int32, Row)] = []
  let probes : Map[Int32, TripProbe] = Map([])
  for i, node in s.nodes {
    let id = i + @ir.SLOTS
    if separate && node is Load(_, _, _) && symbol < @ir.PC {
      forms.push(
        Some({ row: Row::register(symbol), narrow: false, masked: false, }),
      )
      symbol += 1
    } else {
      forms.push(linear_node(node, forms, s.nodes))
    }
    guard node is Check(addr, 4, false, writes) && forms[addr] is Some(form) else {
      continue
    }
    let row = form.row
    let single_page = !separate || fixed[id]
    let mut shared = false
    for (p, base) in groups {
      let delta = (row.bias - base.bias).to_int()
      if delta >= -128 &&
        delta <= 128 &&
        fixed[id] == fixed[p] &&
        base.same(row, 0xffffffffUL) {
        let old = probes[p]
        probes[p] = {
          ..old,
          writes: old.writes || writes,
          low: old.low.min(delta),
          high: old.high.max(delta + 4),
        }
        probes[id] = { anchor: p, delta, low: 0, high: 0, single_page, writes, }
        shared = true
        break
      }
    }
    if !shared {
      groups.push((id, row))
      probes[id] = {
        anchor: id,
        delta: 0,
        low: 0,
        high: 4,
        single_page,
        writes,
      }
    }
  }
  probes
}

///|
pub(all) struct WordRead {
  // The last proven overwrite, then the remaining potential aliases.
  forwarded : Int32?
  hazards : Array[@ir.Store]
  select : Array[@ir.Store]
}

///|
/// Only a shared translation proves a virtual relationship. Compare
/// physical byte ranges for every other possible overlap, including
/// two different mappings of the same backing page.
fn word_read(
  s : @ir.Step,
  ptr : Int32,
  probes : Map[Int32, TripProbe],
) -> WordRead {
  let hazards : Array[@ir.Store] = []
  let select = []
  let mut forwarded = None
  let read = probes.get(ptr)
  for w in s.stores {
    if w.address >= ptr {
      break
    }
    if probes.get(w.address) is Some(write) {
      if read is Some(r) && r.anchor == write.anchor {
        if r.delta == write.delta {
          forwarded = Some(w.value)
          hazards.clear()
          select.clear()
          continue
        }
        if r.delta + 4 <= write.delta || write.delta + 4 <= r.delta {
          continue
        }
      }
      // Even with aliased frames, offsets in a group differ by at
      // most 256, so disjoint dwords above cannot overlap modulo
      // 4096. Their physical addresses need not be contiguous.
      if !write.single_page {
        hazards.push(w)
        continue
      }
      // All these stores fit in one checked interval. Its bounding
      // range can include gaps, at worst causing an extra fallback.
      let mut merged = false
      for k, prev in hazards {
        if probes.get(prev.address) is Some(p) && p.anchor == write.anchor {
          let low = write.delta.min(p.delta)
          let high = (write.delta + 4).max(p.delta + prev.bytes)
          let address = if low == write.delta {
            w.address
          } else {
            prev.address
          }
          hazards[k] = { ..prev, address, bytes: high - low, }
          merged = true
          break
        }
      }
      if merged {
        continue
      }
    } else if read is Some(_) && w.bytes == 4 {
      // A callee can publish its result through an argument pointing
      // into its caller's frame. Select these writes in program order.
      select.push(w)
      continue
    }
    hazards.push(w)
  }
  { forwarded, hazards, select, }
}
