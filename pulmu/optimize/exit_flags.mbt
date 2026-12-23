// SPDX-License-Identifier: MIT

///|
/// A direct edge may discard flags overwritten by its destination,
/// provided the entire destination block has enough budget to start.
/// A short slice or the other arm still needs the complete result.
pub(all) struct ExitFlags {
  early : FixedArray[Bool]
  live : Array[(Int32, Int32)]
  late : Array[(Int32, Int32)]
  target : Int32
  arm : UInt64?
  needed : Int32
}

///|
fn flag_bit(slot : Int32) -> Int32 {
  if slot >= @ir.CF && slot <= @ir.OF {
    1 << slot
  } else {
    0
  }
}

///|
fn pure_integer(n : @ir.Node) -> Bool {
  n
  is (Literal(_)
  | CodeAddress(_)
  | Bin(_, _, _)
  | EvenParity(_)
  | Auxiliary(_, _, _)
  | Overflow(_, _, _, _, _)
  | Bit(_, _)
  | Carry(_, _, _, _)
  | Borrow(_, _, _)
  | Select(_, _, _))
}

///|
/// Limit the proof to the first instruction. It must reach its commit
/// without a memory access, an exceptional exit, or a call to the host.
fn replaced(s : @ir.Step) -> Int32 {
  if s.barrier || !s.stores.is_empty() || s.event is Some(_) {
    return 0
  }
  let mut mask = 0
  for (slot, _) in s.writes {
    mask = mask | flag_bit(slot)
  }
  if mask == 0 {
    return 0
  }
  fn use_value(id : Int32) -> Int32 {
    mask = mask & flag_bit(id).lnot()
    id
  }
  for n in s.nodes {
    guard pure_integer(n) else { return 0 }
    ignore(map_inputs(n, use_value))
  }
  for (_, v) in s.writes {
    ignore(use_value(v))
  }
  mask
}

///|
pub fn exit_flags(
  s : @ir.Step,
  blocks : Array[@cfg.Block],
  labels : Map[UInt64, Int32],
  block : @cfg.Block,
) -> ExitFlags? {
  guard s.writes.length() >= 4 &&
    s.event is None &&
    !s.barrier &&
    s.stores.is_empty() else {
    return None
  }
  let closed = @cfg.two_targets(block)
  guard closed ||
    (block.successors is [only] && @cfg.fixed_target(s) == Some(only)) else {
    return None
  }
  let mut target = -1
  for (slot, id) in s.writes {
    if slot == @ir.PC {
      target = id
    }
  }
  guard target >= 0 else { return None }
  let mut mask = 0
  let mut needed = 0
  let mut arm = None
  // For a conditional branch use the intersection if both arms kill
  // flags. Never assume anything about a missing or foreign target.
  for pc in block.successors {
    guard pc >> 12 == block.pc >> 12 && labels.get(pc) is Some(dst) else {
      continue
    }
    let next = blocks[dst]
    let dead = replaced(next.steps[0])
    if dead == 0 {
      continue
    }
    if mask != 0 {
      mask = mask & dead
      arm = None
    } else {
      mask = dead
      if closed {
        arm = Some(pc)
      }
    }
    needed = needed.max(next.steps.length())
  }
  guard mask != 0 else { return None }
  let late = s.writes.filter(p => (flag_bit(p.0) & mask) != 0)
  guard late.length() >= 3 else { return None }
  let live = s.writes.filter(p => (flag_bit(p.0) & mask) == 0)
  let early = FixedArray::make(@ir.SLOTS + s.nodes.length(), false)
  fn mark(id : Int32) -> Int32 {
    early[id] = true
    id
  }
  for (_, id) in live {
    early[id] = true
  }
  let mut saving = false
  for i = s.nodes.length() - 1; i >= 0; i = i - 1 {
    let n = s.nodes[i]
    guard pure_integer(n) else { return None }
    if early[@ir.SLOTS + i] {
      ignore(map_inputs(n, mark))
    } else if !(n is (Literal(_) | CodeAddress(_))) {
      saving = true
    }
  }
  if saving {
    Some({ early, live, late, target, arm, needed, })
  } else {
    None
  }
}
