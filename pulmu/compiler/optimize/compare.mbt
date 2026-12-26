// SPDX-License-Identifier: MIT

///|
/// Bound a comparison by a shared index or by a zero element on the
/// path that advances both cursors.
pub(all) enum CompareRange {
  Indexed(Int32, Int32, Int32) // index, limit, translated left operand
  Terminated(Int32, Int32, Int32) // left cursor, right cursor, element width
}

///|
pub(all) struct CompareLoop {
  range : CompareRange
  temp : Int32
  count : Int32
  right : Int32
}

///|
fn read_pointer(s : @ir.Step, width : Int32) -> Int32? {
  for node in s.nodes {
    if node is Load(ptr, 0, bytes) && bytes == width {
      return Some(ptr)
    }
  }
  None
}

///|
fn advances(a : @x86.Address, index : Int32, temp : Int32) -> Bool {
  a.address_bits == 64 &&
  a.segment == Flat &&
  a.base != temp &&
  a.index != temp &&
  a.base != @ir.PC &&
  (
    (a.base == index && a.index != index) ||
    (a.base != index && a.index == index && a.shift == 0)
  )
}

///|
fn instruction(image : @ir.Image, s : @ir.Step) -> @x86.Instruction? {
  guard s.pc - image.base < 4096UL && image.contains(s.pc) else { return None }
  let ins = @x86.decode(image.code, (s.pc - image.base).to_int()) catch {
    _ => return None
  }
  if ins.locked || s.next != s.pc + ins.len.to_uint64() {
    None
  } else {
    Some(ins)
  }
}

///|
/// Two cursors. The value compared with [right] is already in a register.
/// On equality, advance right, load the next element at left, advance
/// left and repeat only if that element is nonzero.
pub fn terminated_compare(
  image : @ir.Image,
  blocks : Array[@cfg.Block],
  labels : Map[UInt64, Int32],
  head : @cfg.Block,
  parts : Array[Fragment],
) -> CompareLoop? {
  guard image.long_mode && head.steps.length() == 2 && parts.length() == 1 else {
    return None
  }
  fn cursor(a : @x86.Address) -> Bool {
    a.address_bits == 64 &&
    a.segment == Flat &&
    a.base >= 0 &&
    a.base < @ir.PC &&
    a.index < 0 &&
    a.displacement == 0
  }
  guard instruction(image, head.steps[0])
    is Some(
      {
        op: Binary(Cmp, Reg(temp), Mem(b))
        | Binary(Cmp, Mem(b), Reg(temp)),
        bits,
        ..
      },
    ) &&
    bits is (8 | 16) &&
    cursor(b) &&
    read_pointer(parts[0].step, bits / 8) is Some(right) &&
    instruction(image, head.steps[1]) is Some({ op: JumpIf(5, _), .. }) &&
    labels.get(head.steps[1].next) is Some(next) else {
    return None
  }
  let tail = blocks[next].steps
  fn advance(s : @ir.Step, reg : Int32) -> Bool {
    instruction(image, s)
    is Some({ op: Binary(Add, Reg(dst), Imm(n)), bits: 64, .. }) &&
    dst == reg &&
    n == (bits / 8).to_uint64()
  }
  guard tail.length() == 5 &&
    advance(tail[0], b.base) &&
    instruction(image, tail[1])
    is Some({ op: Extend(Reg(t), Mem(a), w, false), bits: 32 | 64, .. }) &&
    w == bits &&
    t == temp &&
    cursor(a) &&
    a.base != b.base &&
    a.base != temp &&
    b.base != temp &&
    advance(tail[2], a.base) &&
    instruction(image, tail[3])
    is Some({ op: Binary(Test, Reg(x), Reg(y)), bits: size, .. }) &&
    size == bits &&
    x == temp &&
    y == temp &&
    instruction(image, tail[4]) is Some({ op: JumpIf(5, delta), .. }) &&
    tail[4].next + delta.to_int64().reinterpret_as_uint64() == head.pc else {
    return None
  }
  Some({ range: Terminated(a.base, b.base, bits / 8), temp, count: 7, right, })
}

///|
/// Accept a MOVZX/CMP followed by either JNE or the pair JB and JA.
/// All blocks on the fallthrough path must belong to this exact image
/// and translation. Arbitrary entries into their interiors stay scalar.
pub fn compare_loop(
  image : @ir.Image,
  blocks : Array[@cfg.Block],
  labels : Map[UInt64, Int32],
  head : @cfg.Block,
  parts : Array[Fragment],
) -> CompareLoop? {
  guard image.long_mode &&
    head.steps.length() == 3 &&
    parts.length() == 2 &&
    parts[0].end == 1 &&
    read_pointer(parts[0].step, 1) is Some(left) &&
    read_pointer(parts[1].step, 1) is Some(right) else {
    return None
  }
  fn read(s : @ir.Step) -> @x86.Instruction? {
    instruction(image, s)
  }
  guard read(head.steps[0])
    is Some({ op: Extend(Reg(temp), Mem(a), 8, false), bits: 32 | 64, .. }) &&
    read(head.steps[1])
    is Some(
      {
        op: Binary(Cmp, Mem(b), Reg(reg))
        | Binary(Cmp, Reg(reg), Mem(b)),
        bits: 8,
        ..
      },
    ) &&
    temp == reg &&
    read(head.steps[2]) is Some({ op: JumpIf(cc, _), .. }) &&
    labels.get(head.steps[2].next) is Some(next) else {
    return None
  }
  let mut tail = blocks[next]
  let mut count = 6
  if cc != 5 {
    guard tail.steps.length() == 1 &&
      read(tail.steps[0]) is Some({ op: JumpIf(other, _), .. }) &&
      ((cc == 2 && other == 7) || (cc == 7 && other == 2)) &&
      labels.get(tail.steps[0].next) is Some(last) else {
      return None
    }
    tail = blocks[last]
    count += 1
  }
  guard tail.steps.length() == 3 &&
    read(tail.steps[0])
    is Some(
      {
        op: Binary(Add, Reg(index), Imm(1UL))
        | Unary(Inc, Reg(index)),
        bits: 64,
        ..
      },
    ) &&
    read(tail.steps[1])
    is Some({ op: Binary(Cmp, Reg(u), Reg(v)), bits: 64, .. }) &&
    read(tail.steps[2]) is Some({ op: JumpIf(5, delta), .. }) &&
    tail.steps[2].next + delta.to_int64().reinterpret_as_uint64() == head.pc &&
    (u == index || v == index) &&
    u != v &&
    u != temp &&
    v != temp &&
    advances(a, index, temp) &&
    advances(b, index, temp) else {
    return None
  }
  Some({
    range: Indexed(index, if u == index { v } else { u }, left),
    temp,
    count,
    right,
  })
}
