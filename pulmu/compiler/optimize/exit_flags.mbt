// SPDX-License-Identifier: MIT

///|
/// A direct edge may discard flags and registers overwritten by its destination,
/// provided the entire destination block has enough budget to start.
/// A short slice or the other arm still needs the complete result.
pub(all) struct ExitFlags {
  early : FixedArray[Bool]
  live : Array[(Int32, Int32)]
  late : Array[(Int32, Int32)]
  target : Int32
  arm : UInt64?
  needed : Int32
  leased : Bool
}

///|
fn write_bit(slot : Int32) -> Int32 {
  if slot < @ir.PC || (slot >= @ir.CF && slot <= @ir.OF) {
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
  | SignExtend(_, _)
  | EvenParity(_)
  | Auxiliary(_, _, _)
  | Overflow(_, _, _, _, _)
  | Bit(_, _)
  | Carry(_, _, _, _)
  | Borrow(_, _, _)
  | Select(_, _, _))
}

///|
/// A destination can start with register moves before its first flag
/// update. Stop at any instruction that could expose the old state.
fn replaced(steps : Array[@ir.Step], word : Int32?) -> Int32 {
  let mut unread = -1
  let mut killed = 0
  fn use_value(id : Int32) -> Unit {
    unread = unread & write_bit(id).lnot()
  }
  for index, s in steps {
    if s.barrier || !s.stores.is_empty() || s.event is Some(_) {
      break
    }
    for i, n in s.nodes {
      // Only the exact check and load certified by the predecessor
      // can be ignored. A second load could expose the old flags.
      guard pure_integer(n) ||
        (
          index == 0 &&
          word is Some(ptr) &&
          (
            (@ir.SLOTS + i == ptr && n is Check(_, 4, false, false)) ||
            (@ir.SLOTS + i == ptr + 1 && n is Load(base, 0, 4) && base == ptr)
          )
        ) else {
        return killed
      }
      n.each_input(use_value)
    }
    let mut mask = 0
    for (slot, v) in s.writes {
      mask = mask | write_bit(slot)
      use_value(v)
    }
    killed = killed | (mask & unread)
    if s.branches || mask >> @ir.CF != 0 {
      break
    }
  }
  killed
}

///|
pub fn exit_flags(
  s : @ir.Step,
  blocks : Array[@cfg.Block],
  labels : Map[UInt64, Int32],
  block : @cfg.Block,
  leased_word~ : Int32? = None,
  entry_budget~ : Map[UInt64, Int32]? = None,
) -> ExitFlags? {
  guard s.writes.length() >= 4 &&
    s.event is None &&
    !s.barrier &&
    s.stores.is_empty() else {
    return None
  }
  let closed = @cfg.two_targets(block)
  let word = if closed { None } else { leased_word }
  guard closed ||
    (block.successors is [only] && @cfg.fixed_target(s) == Some(only)) else {
    return None
  }
  let mut target = -1
  let mut written = 0
  for (slot, id) in s.writes {
    written = written | write_bit(slot)
    if slot == @ir.PC {
      target = id
    }
  }
  guard target >= 0 else { return None }
  let mut mask = 0
  let mut needed = 0
  let mut arm = None
  // Only count results this fragment actually produced. A register
  // move on one arm must not obscure the flag savings on the other.
  for pc in block.successors {
    guard pc >> 12 == block.pc >> 12 && labels.get(pc) is Some(dst) else {
      continue
    }
    let next = blocks[dst]
    let dead = replaced(next.steps, word) & written
    let common = if mask == 0 { dead } else { mask & dead }
    // Keep a guarded single arm when extending the plan to both
    // destinations would leave too few results to pay for the guard.
    if common.popcnt() < 3 {
      continue
    }
    if mask != 0 {
      arm = None
    } else if closed {
      arm = Some(pc)
    }
    mask = common
    // A prepaid path may check several blocks at this label. An
    // early exit must still see every flag and register written by
    // the predecessor, even if the next instruction overwrites it.
    let cost = match entry_budget {
      Some(guards) => guards.get(pc).unwrap_or(next.steps.length())
      None => next.steps.length()
    }
    needed = needed.max(cost)
  }
  guard mask != 0 else { return None }
  let late = s.writes.filter(p => (write_bit(p.0) & mask) != 0)
  let live = s.writes.filter(p => (write_bit(p.0) & mask) == 0)
  let early = FixedArray::make(@ir.SLOTS + s.nodes.length(), false)
  fn mark(id : Int32) -> Unit {
    early[id] = true
  }
  for (_, id) in live {
    early[id] = true
  }
  let mut saving = false
  for i = s.nodes.length() - 1; i >= 0; i = i - 1 {
    let n = s.nodes[i]
    // A memory comparison must still check its address and execute
    // every load before the branch, even when no flag escapes.
    if n is (Check(_, _, _, false) | Load(_, _, _)) {
      early[@ir.SLOTS + i] = true
    } else {
      guard pure_integer(n) else { return None }
    }
    if early[@ir.SLOTS + i] {
      n.each_input(mark)
    } else if !(n is (Literal(_) | CodeAddress(_))) {
      saving = true
    }
  }
  if saving {
    Some({ early, live, late, target, arm, needed, leased: word is Some(_), })
  } else {
    None
  }
}
