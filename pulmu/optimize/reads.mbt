// SPDX-License-Identifier: MIT

///|
priv struct Read {
  base : Int32
  index : Int32
  scale : Int32
  displacement : UInt64
  width : Int32
  ptr : Int32
}

///|
/// Match the original full-width effective address. A truncated
/// address or segment addition must keep its own check.
fn address_terms(s : @ir.Step, a : Int32) -> (Int32, Int32, Int32, UInt64)? {
  if a < @ir.PC {
    return Some((a, -1, 0, 0UL))
  }
  guard a >= @ir.SLOTS && s.nodes[a - @ir.SLOTS] is Bin(Add, left, right) else {
    return None
  }
  if left >= @ir.SLOTS &&
    s.nodes[left - @ir.SLOTS] is Literal(d) &&
    right < @ir.PC {
    return Some((right, -1, 0, d))
  }
  let (index, scale) = if right < @ir.PC {
    (right, 0)
  } else if right >= @ir.SLOTS &&
    s.nodes[right - @ir.SLOTS] is Bin(Shl, reg, k) &&
    reg < @ir.PC &&
    k >= @ir.SLOTS &&
    s.nodes[k - @ir.SLOTS] is Literal(shift) &&
    shift <= 3UL {
    (reg, shift.to_int())
  } else {
    return None
  }
  if left < @ir.PC {
    return Some((left, index, scale, 0UL))
  }
  guard left >= @ir.SLOTS &&
    s.nodes[left - @ir.SLOTS] is Bin(Add, k, base) &&
    base < @ir.PC &&
    k >= @ir.SLOTS &&
    s.nodes[k - @ir.SLOTS] is Literal(d) else {
    return None
  }
  Some((base, index, scale, d))
}

///|
/// A single ordinary scalar read. Do not move a read across a trap
/// or conditional effect.
fn scalar_read(s : @ir.Step) -> Read? {
  guard !s.barrier && s.event is None && s.stores.is_empty() else {
    return None
  }
  let mut checked = None
  let mut loaded = false
  for i, node in s.nodes {
    match node {
      Check(a, width, false, false) => {
        guard checked is None &&
          width is (1 | 2 | 4 | 8) &&
          address_terms(s, a) is Some((base, index, scale, displacement)) else {
          return None
        }
        checked = Some(Read::{
          base,
          index,
          scale,
          displacement,
          width,
          ptr: @ir.SLOTS + i,
        })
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
      | Auxiliary(_, _, _)
      | Overflow(_, _, _, _, _)
      | Bit(_, _)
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
/// Recognize an exact full-width stack adjustment. POP RSP replaces
/// the stack pointer with its input and must end a group.
fn advance(s : @ir.Step, base : Int32, index : Int32) -> UInt64? {
  let mut distance = 0UL
  for (slot, v) in s.writes {
    if slot == index {
      return None
    }
    if slot != base {
      continue
    }
    guard base == @ir.SP &&
      distance == 0UL &&
      v >= @ir.SLOTS &&
      s.nodes[v - @ir.SLOTS] is Bin(Add, reg, k) &&
      reg == base &&
      k >= @ir.SLOTS &&
      s.nodes[k - @ir.SLOTS] is Literal(n) &&
      n != 0UL else {
      return None
    }
    distance = n
  }
  Some(distance)
}

///|
/// Only the single-page baseline may combine adjacent reads. Its
/// guard covers the entire interval before translating the first
/// address. If it crosses a page, replay from the first instruction.
fn covered_reads(
  steps : Array[@ir.Step],
  start : Int32,
) -> (Int32, Array[Int32], Int32)? {
  guard scalar_read(steps[start]) is Some(first) else { return None }
  let mut offsets : Array[Int32]? = None
  let mut span = first.width.to_uint64()
  let mut displacement = 0UL
  for i = start + 1; i < steps.length(); i = i + 1 {
    guard !steps[i - 1].branches &&
      advance(steps[i - 1], first.base, first.index) is Some(delta_base) &&
      scalar_read(steps[i]) is Some(next) &&
      next.base == first.base &&
      next.index == first.index &&
      next.scale == first.scale else {
      break
    }
    displacement += delta_base
    let delta = displacement + next.displacement - first.displacement
    if delta > span ||
      !@bounds.contains(0UL, 4096UL, delta, next.width.to_uint64()) {
      break
    }
    span = span.max(delta + next.width.to_uint64())
    if offsets is Some(list) {
      list.push(delta.to_int())
    } else {
      offsets = Some([0, delta.to_int()])
    }
  }
  offsets.map(list => (first.ptr, list, span.to_int()))
}
