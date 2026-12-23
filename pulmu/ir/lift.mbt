// SPDX-License-Identifier: MIT

///|
fn Step::vector(
  self : Step,
  dst : @x86.Operand,
  src : @x86.Operand,
  aligned : Bool,
) -> Unit {
  let (lo, hi) = match src {
    Xmm(i) => (XMM + 2 * i, XMM + 2 * i + 1)
    Mem(a) => {
      let ptr = self.node(Check(self.address(a), 16, aligned, false))
      (self.node(Load(ptr, 0, 8)), self.node(Load(ptr, 8, 8)))
    }
    _ => abort("invalid vector source")
  }
  match dst {
    Xmm(i) => {
      self.put(XMM + 2 * i, lo)
      self.put(XMM + 2 * i + 1, hi)
    }
    Mem(a) => {
      let ptr = self.node(Check(self.address(a), 16, aligned, true))
      self.stores.push({ address: ptr, offset: 0, bytes: 8, value: lo, })
      self.stores.push({ address: ptr, offset: 8, bytes: 8, value: hi, })
    }
    _ => abort("invalid vector destination")
  }
}

///|
fn Step::push(
  self : Step,
  value : Int32,
  bytes : Int32,
  native : Int32,
) -> Unit {
  let sp = self.trim(self.bin(Sub, SP, self.lit(bytes.to_uint64())), native)
  let address = self.node(Check(sp, bytes, false, true))
  self.stores.push({ address, offset: 0, bytes, value, })
  self.put(SP, sp)
}

///|
fn Step::pop(
  self : Step,
  bytes : Int32,
  extra : Int32,
  native : Int32,
) -> Int32 {
  let address = self.node(Check(SP, bytes, false, false))
  let sp = self.bin(Add, SP, self.lit((bytes + extra).to_uint64()))
  self.put(SP, self.trim(sp, native))
  self.node(Load(address, 0, bytes))
}

///|
pub fn lift(
  ins : @x86.Instruction,
  pc : UInt64,
  long_mode~ : Bool = true,
) -> Step raise @x86.DecodeError {
  let native = if long_mode { 64 } else { 32 }
  let next = (pc + ins.len.to_uint64()) & mask(native)
  let branches = ins.op
    is (Jump(_) | JumpIf(_, _) | Indirect(_, _) | Call(_) | Ret(_))
  let s : Step = { nodes: [], writes: [], stores: [], pc, next, branches, }
  let w = ins.bits
  fn target(delta : Int32) -> Int32 {
    s.lit((next + delta.to_int64().reinterpret_as_uint64()) & mask(native))
  }
  match ins.op {
    Nop => ()
    Move(dst, src) => s.write(dst, s.read(src, w), w)
    Extend(dst, src, from, signed) => {
      let value = s.read(src, from)
      let v = if signed {
        let count = s.lit((64 - from).to_uint64())
        s.bin(Sar, s.bin(Shl, value, count), count)
      } else {
        value
      }
      s.write(dst, v, w)
    }
    Lea(dst, addr) => s.write(dst, s.address(addr, lea=true), w)
    Exchange(a, b) => {
      // A memory XCHG needs atomic semantics even without LOCK.
      if a is Mem(_) || b is Mem(_) {
        raise @x86.Unsupported
      }
      let left = s.read(a, w)
      let right = s.read(b, w)
      s.write(a, right, w)
      s.write(b, left, w)
    }
    Binary(kind, dst, src) =>
      s.alu(kind, dst, s.read(dst, w), s.read(src, w), w)
    Unary(kind, dst) => {
      let v = s.read(dst, w)
      if kind == Neg {
        s.alu(kind, dst, s.lit(0UL), v, w)
      } else {
        s.alu(kind, dst, v, s.lit(1UL), w)
      }
    }
    ByteSwap(dst) => s.write(dst, s.node(ByteSwap(s.read(dst, w), w)), w)
    SetIf(cc, dst) => s.write(dst, s.condition(cc), w)
    MoveIf(cc, dst, src) => {
      // CMOV faults on a bad source even when the condition is false.
      let value = s.read(src, w)
      s.write(dst, s.node(Select(s.condition(cc), value, s.read(dst, w))), w)
    }
    Jump(delta) => s.put(PC, target(delta))
    JumpIf(cc, delta) =>
      s.put(PC, s.node(Select(s.condition(cc), target(delta), s.lit(next))))
    Call(delta) => {
      s.push(s.lit(next), w / 8, native)
      s.put(PC, target(delta))
    }
    Indirect(src, call) => {
      let dest = s.read(src, w)
      if call {
        s.push(s.lit(next), w / 8, native)
      }
      s.put(PC, dest)
    }
    Ret(pop) => s.put(PC, s.pop(w / 8, pop, native))
    Push(src) => s.push(s.read(src, w), w / 8, native)
    Pop(dst) => s.write(dst, s.pop(w / 8, 0, native), w)
    VectorMove(dst, src, aligned) => s.vector(dst, src, aligned)
  }
  if !branches {
    s.put(PC, s.lit(next))
  }
  s
}
