// SPDX-License-Identifier: MIT

///|
priv struct Read {
  base : Int32
  displacement : UInt64
  width : Int32
  ptr : Int32
}

///|
/// A single ordinary scalar read at a flat, full-width register plus
/// displacement. Do not move a read across a trap or conditional effect.
fn scalar_read(s : @ir.Step) -> Read? {
  guard !s.barrier && !s.branches && s.event is None && s.stores.is_empty() else {
    return None
  }
  let mut checked = None
  let mut loaded = false
  for i, node in s.nodes {
    match node {
      Check(a, width, false, false) => {
        guard checked is None &&
          width is (1 | 2 | 4 | 8) &&
          a >= @ir.SLOTS &&
          s.nodes[a - @ir.SLOTS] is Bin(Add, k, base) &&
          base < @ir.PC &&
          k >= @ir.SLOTS &&
          s.nodes[k - @ir.SLOTS] is Literal(displacement) else {
          return None
        }
        checked = Some(Read::{ base, displacement, width, ptr: @ir.SLOTS + i, })
      }
      Load(ptr, 0, width) => {
        guard !loaded && checked is Some(r) && r.ptr == ptr && r.width == width else {
          return None
        }
        loaded = true
      }
      Literal(_)
      | CodeAddress(_)
      | Bin(_, _, _)
      | EvenParity(_)
      | Carry(_, _, _, _)
      | Borrow(_, _, _)
      | Select(_, _, _) => ()
      _ => return None
    }
  }
  if loaded {
    checked
  } else {
    None
  }
}

///|
/// The first check dominates only reads of a subset of the same bytes.
/// No second page, alignment check or new permission can be involved.
/// Keep each distinct load even if two displacements are identical.
fn covered_reads(
  steps : Array[@ir.Step],
  start : Int32,
) -> (Int32, Array[Int32])? {
  guard scalar_read(steps[start]) is Some(first) else { return None }
  let mut offsets : Array[Int32]? = None
  for i = start + 1; i < steps.length(); i = i + 1 {
    guard !steps[i - 1].writes.any(w => w.0 == first.base) &&
      scalar_read(steps[i]) is Some(next) &&
      next.base == first.base else {
      break
    }
    let delta = next.displacement - first.displacement
    if !@bounds.contains(
        0UL,
        first.width.to_uint64(),
        delta,
        next.width.to_uint64(),
      ) {
      break
    }
    if offsets is Some(list) {
      list.push(delta.to_int())
    } else {
      offsets = Some([0, delta.to_int()])
    }
  }
  offsets.map(list => (first.ptr, list))
}
