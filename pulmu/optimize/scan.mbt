// SPDX-License-Identifier: MIT

///|
/// An affine address, a single induction variable and a zero test on
/// the loaded element. All other changes are overwritten by the next
/// scalar iteration. Accept the original masked compare as well as the
/// folded comparison produced by value numbering.
pub(all) struct Scan {
  index : Int32
  increment : UInt64
  width : Int32
  search : (Int32, Int32)? // needle register, instructions on the non-match path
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
  fn check(id : Int32) -> Int32 {
    if id >= @ir.PC && id < @ir.SLOTS {
      safe = false
    }
    id
  }
  let delta = FixedArray::make(@ir.SLOTS + s.nodes.length(), 0UL)
  delta[index] = increment
  for k, n in s.nodes {
    let id = @ir.SLOTS + k
    ignore(map_inputs(n, check))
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
      Bin(_, _, _)
      | EvenParity(_)
      | Auxiliary(_, _, _)
      | Overflow(_, _, _, _, _)
      | Bit(_, _)
      | Borrow(_, _, _)
      | Carry(_, _, _, _)
      | Select(_, _, _) if id > ptr => ()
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
  guard image.long_mode &&
    steps.length() is (3 | 6) &&
    head.successors.length() == 2 &&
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
  Some({ index: a.base, increment: n, width, search: Some((needle, 6)), })
}
