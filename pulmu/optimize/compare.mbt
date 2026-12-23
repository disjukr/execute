// SPDX-License-Identifier: MIT

///|
/// Two byte streams and a single index. On the equality path the load
/// register and the induction variable are the only changing GPRs.
pub(all) struct CompareLoop {
  index : Int32
  limit : Int32
  temp : Int32
  count : Int32
  left : Int32
  right : Int32
}

///|
fn byte_pointer(s : @ir.Step) -> Int32? {
  for node in s.nodes {
    if node is Load(ptr, 0, 1) {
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
    byte_pointer(parts[0].step) is Some(left) &&
    byte_pointer(parts[1].step) is Some(right) else {
    return None
  }
  fn read(s : @ir.Step) -> @x86.Instruction? {
    let ins = @x86.decode(image.code, (s.pc - image.base).to_int()) catch {
      _ => return None
    }
    if ins.locked || s.next != s.pc + ins.len.to_uint64() {
      None
    } else {
      Some(ins)
    }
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
    index,
    limit: if u == index {
      v
    } else {
      u
    },
    temp,
    count,
    left,
    right,
  })
}
