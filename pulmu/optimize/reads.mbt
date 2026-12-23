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
  guard !s.barrier && s.event is None && s.stores.is_empty() else {
    return None
  }
  let mut checked = None
  let mut loaded = false
  for i, node in s.nodes {
    match node {
      Check(a, width, false, false) => {
        if a < @ir.PC && checked is None && width is (1 | 2 | 4 | 8) {
          checked = Some(Read::{
            base: a,
            displacement: 0UL,
            width,
            ptr: @ir.SLOTS + i,
          })
          continue
        }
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
fn advance(s : @ir.Step, base : Int32) -> UInt64? {
  let mut distance = 0UL
  for (slot, v) in s.writes {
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
      advance(steps[i - 1], first.base) is Some(delta_base) &&
      scalar_read(steps[i]) is Some(next) &&
      next.base == first.base else {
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
