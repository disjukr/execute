// SPDX-License-Identifier: MIT

///|
/// A page of warm interpreter entries belongs to exactly one immutable
/// code snapshot. Starts may overlap and need independent visit counts.
pub struct WarmPage {
  priv image : @ir.Image
  priv counts : Map[UInt64, Ref[Int32]]
  priv groups : FixedArray[FixedArray[Run?]?]
}

///|
pub fn WarmPage::new(
  image : @ir.Image,
  counts : Map[UInt64, Ref[Int32]],
) -> WarmPage {
  { image, counts, groups: FixedArray::make(32, None), }
}

///|
priv struct Run {
  visits : Ref[Int32]
  steps : FixedArray[Prepared]
  branches : Bool
}

///|
priv struct Prepared {
  next : UInt64
  op : Action
}

///|
/// Resolve the common Win64 operand shapes once. Unusual forms keep
/// their original decoder output and use the same single-step path.
priv enum Action {
  Load(Int32, Int32, UInt64, Int32)
  Store(Int32, Int32, UInt64, Int32)
  Copy(Int32, Int32, UInt64)
  Set(Int32, UInt64)
  Address(Int32, Int32, UInt64, UInt64)
  AluReg(@x86.Alu, Int32, Int32, Int32)
  AluImm(@x86.Alu, Int32, UInt64, Int32)
  Branch(Int32, UInt64)
  Go(UInt64)
  Push(Int32)
  Pop(Int32)
  Call(UInt64)
  Ret(Int32, @ir.BranchHistory)
  Extend(Int32, Int32, UInt64, UInt64, UInt64)
  ReadExtend(Int32, Int32, UInt64, Int32, UInt64, UInt64)
  Unary(@x86.Alu, Int32, Int32)
  AluLoad(@x86.Alu, Int32, Int32, UInt64, Int32)
  CompareMem(@x86.Alu, Int32, UInt64, Int32, UInt64)
  Other(@x86.Instruction)
}

///|
fn simple(a : @x86.Address) -> Bool {
  a.address_bits == 64 &&
  a.segment is Flat &&
  a.index < 0 &&
  a.base >= 0 &&
  a.base != @ir.PC
}

///|
fn prepare(image : @ir.Image, ins : @x86.Instruction, next : UInt64) -> Action {
  if ins.locked {
    return Other(ins)
  }
  let w = ins.bits
  match ins.op {
    Move(Reg(i), Mem(a)) if w >= 32 && simple(a) =>
      Load(i, a.base, a.displacement.to_int64().reinterpret_as_uint64(), w / 8)
    Move(Mem(a), Reg(i)) if simple(a) =>
      Store(i, a.base, a.displacement.to_int64().reinterpret_as_uint64(), w / 8)
    Move(Reg(i), Reg(j)) if w >= 32 => Copy(i, j, @ir.mask(w))
    Move(Reg(i), Imm(n)) if w >= 32 => Set(i, n & @ir.mask(w))
    Lea(Reg(i), a) if w >= 32 && simple(a) =>
      Address(
        i,
        a.base,
        a.displacement.to_int64().reinterpret_as_uint64(),
        @ir.mask(w),
      )
    Binary(op, Reg(i), Reg(j)) if op
      is (And | Or | Xor | Add | Sub | Cmp | Test) => AluReg(op, i, j, w)
    Binary(op, Reg(i), Imm(n)) if op
      is (And | Or | Xor | Add | Sub | Cmp | Test) => AluImm(op, i, n, w)
    Push(Reg(i)) if w == 64 => Push(i)
    Pop(Reg(i)) if w == 64 => Pop(i)
    Call(delta) if w == 64 =>
      Call(next + delta.to_int64().reinterpret_as_uint64())
    Ret(extra) if w == 64 &&
      image.history(next - ins.len.to_uint64()) is Some(h) => Ret(extra, h)
    Extend(Reg(i), Reg(j), bits, signed) if w >= 32 =>
      Extend(
        i,
        j,
        @ir.mask(bits),
        if signed {
          1UL << (bits - 1)
        } else {
          0UL
        },
        @ir.mask(w),
      )
    Extend(Reg(i), Mem(a), bits, signed) if w >= 32 && simple(a) =>
      ReadExtend(
        i,
        a.base,
        a.displacement.to_int64().reinterpret_as_uint64(),
        bits / 8,
        if signed {
          1UL << (bits - 1)
        } else {
          0UL
        },
        @ir.mask(w),
      )
    Unary(op, Reg(i)) if op is (Inc | Dec | Neg | Not) => Unary(op, i, w)
    Binary(op, Reg(i), Mem(a)) if op
      is (And | Or | Xor | Add | Sub | Cmp | Test) &&
      simple(a) =>
      AluLoad(
        op,
        i,
        a.base,
        a.displacement.to_int64().reinterpret_as_uint64(),
        w,
      )
    Binary(op, Mem(a), Imm(n)) if op is (Cmp | Test) && simple(a) =>
      CompareMem(
        op,
        a.base,
        a.displacement.to_int64().reinterpret_as_uint64(),
        w,
        n,
      )
    JumpIf(cc, delta) =>
      Branch(cc, next + delta.to_int64().reinterpret_as_uint64())
    Jump(delta) => Go(next + delta.to_int64().reinterpret_as_uint64())
    _ => Other(ins)
  }
}

///|
/// Installing code replaces the counter even if the image is unchanged.
pub fn WarmPage::discard(self : WarmPage, pc : UInt64) -> Unit {
  let pos = pc - self.image.base
  if pos < 4096UL && self.groups[pos.to_int() >> 7] is Some(group) {
    group[pos.to_int() & 127] = None
  }
}

///|
/// Only walk instructions already decoded by the normal execution path.
/// A fetch window beyond the current page can finish the last one.
fn WarmPage::record(self : WarmPage, pc : UInt64, visits : Ref[Int32]) -> Unit {
  let pos = (pc - self.image.base).to_int()
  let group = match self.groups[pos >> 7] {
    Some(group) => group
    None => {
      let group = FixedArray::make(128, None)
      self.groups[pos >> 7] = Some(group)
      group
    }
  }
  if group[pos & 127] is Some(_) {
    return
  }
  let mut at = pc
  let mut branches = false
  let steps = []
  while at - self.image.base < 4096UL &&
        self.image.known(at) is Some(Decoded(ins)) {
    let next = at + ins.len.to_uint64()
    steps.push({ next, op: prepare(self.image, ins, next), })
    if ins.op is (Jump(_) | JumpIf(_, _) | Ret(_) | Call(_) | Indirect(_, _)) {
      branches = true
      break
    }
    at = next
  }
  let run = {
    visits,
    steps: FixedArray::makei(steps.length(), i => steps[i]),
    branches,
  }
  group[pos & 127] = Some(run)
}

///|
/// The caller reserves enough budget for the whole run. Commit PC at
/// the boundary, a faulting instruction, or a store to executable memory.
fn Cpu::replay(
  self : Cpu,
  bus : Bus,
  image : @ir.Image,
  start : UInt64,
  run : Run,
) -> UInt64 {
  let v = self.values
  let mut pc = start
  for i, step in run.steps {
    match step.op {
      Copy(dst, src, mask) => v[dst] = v[src] & mask
      Set(dst, n) => v[dst] = n
      Address(dst, base, d, mask) => v[dst] = (v[base] + d) & mask
      Load(dst, base, d, bytes) => {
        let n = self.word(bus, v[base] + d, bytes)
        if self.stop is ReadFault(_) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
        v[dst] = n
      }
      Store(src, base, d, bytes) => {
        if !self.put_word(bus, v[base] + d, bytes, v[src] & @ir.mask(bytes * 8)) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
        if self.stop is CodeChanged {
          v[@ir.PC] = step.next
          return i.to_uint64() + 1UL
        }
      }
      AluReg(op, dst, src, bits) =>
        binary(v, op, dst, bits, v[dst] & @ir.mask(bits), v[src])
      AluImm(op, dst, n, bits) =>
        binary(v, op, dst, bits, v[dst] & @ir.mask(bits), n)
      Extend(dst, src, mask, sign, limit) =>
        v[dst] = (((v[src] & mask) ^ sign) - sign) & limit
      ReadExtend(dst, base, d, bytes, sign, limit) => {
        let n = self.word(bus, v[base] + d, bytes)
        if self.stop is ReadFault(_) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
        v[dst] = ((n ^ sign) - sign) & limit
      }
      AluLoad(op, dst, base, d, bits) => {
        let n = self.word(bus, v[base] + d, bits / 8)
        if self.stop is ReadFault(_) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
        binary(v, op, dst, bits, v[dst] & @ir.mask(bits), n)
      }
      CompareMem(op, base, d, bits, n) => {
        let x = self.word(bus, v[base] + d, bits / 8)
        if self.stop is ReadFault(_) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
        binary(v, op, -1, bits, x, n)
      }
      Unary(op, dst, bits) => unary(v, op, dst, bits)
      Push(src) => {
        if !self.push(bus, v[src]) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
        if self.stop is CodeChanged {
          v[@ir.PC] = step.next
          return i.to_uint64() + 1UL
        }
      }
      Pop(dst) =>
        if !self.pop(bus, dst, 0) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
      Call(target) => {
        if !self.push(bus, step.next) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
        v[@ir.PC] = target
        return i.to_uint64() + 1UL
      }
      Ret(extra, history) => {
        if !self.pop(bus, @ir.PC, extra) {
          v[@ir.PC] = pc
          return i.to_uint64()
        }
        history.observe(v[@ir.PC])
        return i.to_uint64() + 1UL
      }
      Branch(cc, target) => {
        v[@ir.PC] = if taken(v, cc) { target } else { step.next }
        return i.to_uint64() + 1UL
      }
      Go(target) => {
        v[@ir.PC] = target
        return i.to_uint64() + 1UL
      }
      Other(ins) => {
        v[@ir.PC] = pc
        match self.direct(bus, ins, step.next) {
          Faulted | Graph => return i.to_uint64()
          Returned | Indirect => {
            if !(self.stop is CodeChanged) {
              image.observe_indirect(pc, v[@ir.PC])
            }
            return i.to_uint64() + 1UL
          }
          Fixed => return i.to_uint64() + 1UL
          FallThrough =>
            if self.stop is CodeChanged {
              return i.to_uint64() + 1UL
            }
        }
      }
    }
    pc = step.next
  }
  v[@ir.PC] = pc
  run.steps.length().to_uint64()
}
