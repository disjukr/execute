// SPDX-License-Identifier: MIT

///|
/// Which lane can end the loop, and what state its scalar tail needs.
pub(all) enum Search {
  UntilZero(Int32) // a matching or zero element
  Counted(Int32, Int32?) // remaining element count, needle register or zero
  IndexedZero(Int32) // exclusive end index
}

///|
/// An affine address, a single induction variable and a zero test on
/// the loaded element. All other changes are overwritten by the next
/// scalar iteration. Accept the original masked compare as well as the
/// folded comparison produced by value numbering.
pub(all) struct Scan {
  index : Int32
  increment : UInt64
  width : Int32
  search : Search?
}

///|
pub fn scan(s : @ir.Step) -> Scan? {
  guard s.branches && s.event is None && !s.barrier && s.stores.is_empty() else {
    return None
  }
  fn node(id : Int32) -> @ir.Node? {
    if id < @ir.SLOTS {
      None
    } else {
      Some(s.nodes[id - @ir.SLOTS])
    }
  }
  let mut index = -1
  let mut increment = 0UL
  let mut loaded = -1
  for (slot, value) in s.writes {
    if value >= @ir.PC && value < @ir.SLOTS {
      return None
    }
    if slot == @ir.PC {
      guard node(value) is Some(Select(condition, yes, _)) &&
        node(yes) == Some(CodeAddress(s.pc)) &&
        node(condition) is Some(Bin(Xor, eq, one)) &&
        node(one) == Some(Literal(1UL)) &&
        node(eq) is Some(Bin(Eq, read, zero)) &&
        node(zero) == Some(Literal(0UL)) else {
        return None
      }
      loaded = read
    } else if slot < @ir.PC {
      guard index < 0 && node(value) is Some(Bin(Add, a, b)) else {
        return None
      }
      index = slot
      if a == slot && node(b) is Some(Literal(n)) {
        increment = n
      } else if b == slot && node(a) is Some(Literal(n)) {
        increment = n
      } else {
        return None
      }
    } else if slot > @ir.OF {
      return None
    }
  }
  // CMP m,0 materializes a subtraction and truncates its result at
  // operand width. Only strip a mask that retains every loaded bit.
  let mut mask = 0xffffffffffffffffUL
  if node(loaded) is Some(Bin(And, value, bits)) &&
    node(bits) is Some(Literal(keep)) {
    mask = keep
    loaded = value
  }
  if node(loaded) is Some(Bin(Sub, value, rhs)) &&
    node(rhs) == Some(Literal(0UL)) {
    loaded = value
  }
  guard index >= 0 &&
    loaded >= @ir.SLOTS &&
    node(loaded) is Some(Load(ptr, 0, width)) &&
    width is (1 | 2 | 4 | 8) &&
    mask.lnot() << (64 - width * 8) == 0UL &&
    node(ptr) is Some(Check(addr, bytes, false, false)) &&
    bytes == width else {
    return None
  }
  // A carried flag would need its intermediate value after a skip.
  // The only loop-carried input allowed here is the induction variable.
  let mut safe = true
  fn check(id : Int32) -> Unit {
    if id >= @ir.PC && id < @ir.SLOTS {
      safe = false
    }
  }
  let delta = FixedArray::make(@ir.SLOTS + s.nodes.length(), 0UL)
  delta[index] = increment
  for k, n in s.nodes {
    let id = @ir.SLOTS + k
    n.each_input(check)
    match n {
      Check(_, _, _, _) if id == ptr =>
        if delta[addr] != width.to_uint64() {
          return None
        }
      Load(_, _, _) if id == loaded => ()
      Literal(_) | CodeAddress(_) => ()
      Bin(Add, a, b) => delta[id] = delta[a] + delta[b]
      Bin(Sub, a, b) => delta[id] = delta[a] - delta[b]
      Bin(Shl, a, b) if node(b) is Some(Literal(bits)) =>
        delta[id] = delta[a] << (bits.to_int() & 63)
      _ if id > ptr && pure_integer(n) => ()
      _ => return None
    }
  }
  if safe {
    Some({ index, increment, width, search: None, })
  } else {
    None
  }
}

///|
/// A bounded search never reads past its logical length. Only the
/// first comparison can fault. Both exits reconstruct their flags in
/// the scalar tail, including when the count is exactly one vector.
fn counted_search(
  image : @ir.Image,
  blocks : Array[@cfg.Block],
  labels : Map[UInt64, Int32],
  head : @cfg.Block,
) -> Scan? {
  let steps = head.steps
  guard steps.length() == 2 &&
    instruction(image, steps[0])
    is Some({ op: Binary(Cmp, Mem(a), rhs), bits, .. }) &&
    bits is (8 | 16) &&
    a.address_bits == 64 &&
    a.segment == Flat &&
    a.base >= 0 &&
    a.base < @ir.PC &&
    instruction(image, steps[1]) is Some({ op: JumpIf(4, _), .. }) &&
    labels.get(steps[1].next) is Some(dst) else {
    return None
  }
  let tail = blocks[dst].steps
  guard tail.length() == 3 &&
    instruction(image, tail[0])
    is Some({ op: Binary(Add, Reg(index), Imm(n)), bits: 64, .. }) &&
    instruction(image, tail[1]) is Some({ op, bits: 64, .. }) &&
    instruction(image, tail[2]) is Some({ op: JumpIf(5, delta), .. }) &&
    tail[2].next + delta.to_int64().reinterpret_as_uint64() == head.pc else {
    return None
  }
  let width = bits / 8
  if op is Binary(Cmp, Reg(u), Reg(v)) {
    guard n == 1UL &&
      u != v &&
      (u == index || v == index) &&
      rhs is Imm(0UL) &&
      a.base != index &&
      a.index == index &&
      1 << a.shift == width else {
      return None
    }
    let limit = if u == index { v } else { u }
    return Some({
      index,
      increment: n,
      width,
      search: Some(IndexedZero(limit)),
    })
  }
  let remaining = match op {
    Binary(Add, Reg(r), Imm(0xffffffffffffffffUL))
    | Binary(Sub, Reg(r), Imm(1UL))
    | Unary(Dec, Reg(r)) => r
    _ => return None
  }
  guard a.index < 0 &&
    a.base == index &&
    remaining != index &&
    n == width.to_uint64() else {
    return None
  }
  let needle = match rhs {
    Reg(reg) if reg != index && reg != remaining => Some(reg)
    Imm(0UL) => None
    _ => return None
  }
  Some({ index, increment: n, width, search: Some(Counted(remaining, needle)), })
}

///|
/// A search for the first or last occurrence. A lane can only be
/// skipped if it is nonzero and its low bits differ from the needle.
/// Wider comparisons can reject more candidates on the scalar path.
pub fn search(
  image : @ir.Image,
  blocks : Array[@cfg.Block],
  labels : Map[UInt64, Int32],
  head : @cfg.Block,
) -> Scan? {
  let steps = head.steps
  guard image.long_mode && head.successors.length() == 2 else { return None }
  if steps.length() == 2 {
    return counted_search(image, blocks, labels, head)
  }
  guard steps.length() is (3 | 6) &&
    steps[0].nodes.any(n => n is Load(_, 0, 1 | 2)) &&
    instruction(image, steps[0])
    is Some({ op: Extend(Reg(temp), Mem(a), bits, _), bits: 32 | 64, .. }) &&
    bits is (8 | 16) &&
    a.address_bits == 64 &&
    a.segment == Flat &&
    a.index < 0 &&
    a.displacement == 0 &&
    a.base >= 0 &&
    a.base < @ir.PC &&
    a.base != temp &&
    instruction(image, steps[1])
    is Some({ op: Binary(Cmp, Reg(x), Reg(y)), bits: cmp, .. }) &&
    cmp >= bits &&
    (x == temp || y == temp) &&
    x != y else {
    return None
  }
  let needle = if x == temp { y } else { x }
  guard needle != a.base else { return None }
  let tail = if steps.length() == 3 {
    guard instruction(image, steps[2]) is Some({ op: JumpIf(4, _), .. }) &&
      labels.get(steps[2].next) is Some(dst) &&
      blocks[dst].steps.length() == 3 else {
      return None
    }
    blocks[dst].steps[:]
  } else {
    // A false 32-bit CMOV also clears the high half of its destination.
    guard instruction(image, steps[2])
      is Some({ op: MoveIf(4, Reg(out), Reg(ptr)), bits: 64, .. }) &&
      ptr == a.base &&
      out != ptr &&
      out != temp &&
      out != needle else {
      return None
    }
    steps[3:]
  }
  let width = bits / 8
  guard instruction(image, tail[0])
    is Some({ op: Binary(Add, Reg(cursor), Imm(n)), bits: 64, .. }) &&
    cursor == a.base &&
    n == width.to_uint64() &&
    instruction(image, tail[1])
    is Some({ op: Binary(Test, Reg(u), Reg(v)), bits: size, .. }) &&
    size >= bits &&
    u == temp &&
    v == temp &&
    instruction(image, tail[2]) is Some({ op: JumpIf(5, delta), .. }) &&
    tail[2].next + delta.to_int64().reinterpret_as_uint64() == head.pc else {
    return None
  }
  Some({ index: a.base, increment: n, width, search: Some(UntilZero(needle)), })
}
