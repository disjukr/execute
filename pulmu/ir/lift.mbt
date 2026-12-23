// SPDX-License-Identifier: MIT

///|
fn Step::read_vector(
  self : Step,
  src : @x86.Operand,
  aligned : Bool,
) -> (Int32, Int32) {
  match src {
    Xmm(i) => (XMM + 2 * i, XMM + 2 * i + 1)
    Mem(a) => {
      let ptr = self.node(Check(self.address(a), 16, aligned, false))
      (self.node(Load(ptr, 0, 8)), self.node(Load(ptr, 8, 8)))
    }
    _ => abort("invalid vector source")
  }
}

///|
fn Step::vector(
  self : Step,
  dst : @x86.Operand,
  src : @x86.Operand,
  aligned : Bool,
) -> Unit {
  let (lo, hi) = self.read_vector(src, aligned)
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
) -> Step {
  let native = if long_mode { 64 } else { 32 }
  let next = (pc + ins.len.to_uint64()) & mask(native)
  let branches = ins.op
    is (Jump(_) | JumpIf(_, _) | Indirect(_, _) | Call(_) | Ret(_) | System(_)) ||
    (ins.op is StringOp(_, _, _, rep) && rep != 0)
  let s : Step = {
    nodes: [],
    writes: [],
    stores: [],
    pc,
    next,
    branches,
    rmw: None,
    event: if ins.op is System(kind) {
      Some(kind)
    } else {
      None
    },
    barrier: ins.locked || ins.op is Fence,
  }
  let w = ins.bits
  fn target(delta : Int32) -> Int32 {
    s.lit((next + delta.to_int64().reinterpret_as_uint64()) & mask(native))
  }
  match ins.op {
    Nop | Fence => ()
    StringOp(kind, ab, seg, rep) => s.string_op(kind, ab, seg, rep, w)
    Direction(backwards) =>
      s.put(
        REST,
        if backwards {
          s.bin(Or, REST, s.lit(0x400UL))
        } else {
          s.bin(And, REST, s.lit(0x400UL.lnot()))
        },
      )
    FloatControl(mem, load, simd) => {
      let slot = if simd { MXCSR } else { FCW }
      if load {
        let v = s.read(mem, w)
        if simd {
          ignore(s.node(TrapIf(s.bin(Shr, v, s.lit(16UL)), 18)))
        }
        s.put(slot, v)
      } else {
        s.write(mem, slot, w)
      }
    }
    Divide(src, signed) => s.divide(src, w, signed)
    ExtendPair => s.write(Reg(2), s.bin(Sub, s.lit(0UL), s.bit(0, w - 1)), w)
    Multiply(src, signed) => s.multiply(None, Reg(0), src, w, signed)
    SignedProduct(dst, a, b) => s.multiply(Some(dst), a, b, w, true)
    System(kind) => {
      if kind == Syscall {
        s.put(1, s.lit(next))
        s.put(11, s.flags())
      }
      s.put(PC, s.lit(next))
    }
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
      let left = s.read(a, w, write=true)
      let right = s.read(b, w)
      s.write(a, right, w)
      s.write(b, left, w)
    }
    ExchangeAdd(dst, src) => {
      let a = s.read(dst, w, write=true)
      let b = s.read(src, w)
      s.write(src, a, w)
      s.alu(Add, dst, a, b, w)
    }
    CompareExchange(dst, src) => {
      let a = s.read(Reg(0), w)
      let b = s.read(dst, w, write=true)
      let v = s.read(src, w)
      let success = s.bin(Eq, a, b)
      s.alu(Cmp, Reg(0), a, b, w)
      if dst != Reg(0) {
        if w == 32 {
          s.put(0, s.node(Select(success, 0, b)))
        } else {
          s.write(Reg(0), s.node(Select(success, a, b)), w)
        }
      }
      if w == 32 && dst is Reg(index) {
        s.put(index, s.node(Select(success, v, index)))
      } else {
        s.write(dst, s.node(Select(success, v, b)), w)
      }
    }
    Binary(kind, dst, src) =>
      s.alu(
        kind,
        dst,
        s.read(dst, w, write=!(kind is (Cmp | Test))),
        s.read(src, w),
        w,
      )
    Unary(kind, dst) => {
      let v = s.read(dst, w, write=true)
      if kind == Neg {
        s.alu(kind, dst, s.lit(0UL), v, w)
      } else {
        s.alu(kind, dst, v, s.lit(1UL), w)
      }
    }
    Shift(kind, dst, count, src) => s.shift(kind, dst, count, src, w)
    BitTest(kind, dst, index) => s.test_bit(kind, dst, index, w)
    Scan(kind, dst, src) => s.scan(kind, dst, src, w)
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
    CompareFloat(dst, src, quiet) => s.compare_float(dst, src, w, quiet)
    FloatMath(op, dst, src, scalar) => s.float_math(op, dst, src, w, scalar)
    ScalarMove(dst, src, clear) => s.scalar_move(dst, src, w, clear)
    Narrow(dst, src, signed) => {
      let slot = XMM + dst * 2
      let (lo, hi) = s.read_vector(src, true)
      s.put(slot, s.node(Narrow(w, signed, slot, slot + 1)))
      s.put(slot + 1, s.node(Narrow(w, signed, lo, hi)))
    }
    MoveMask(dst, src) =>
      s.put(dst, s.node(MoveMask(w, XMM + src * 2, XMM + src * 2 + 1)))
    Shuffle(dst, src, lo, hi) => {
      let slot = XMM + dst * 2
      let (c, d) = if src is Imm(_) {
        let zero = s.lit(0UL)
        (zero, zero)
      } else {
        s.read_vector(src, true)
      }
      s.put(slot, s.node(Shuffle(slot, slot + 1, c, d, lo)))
      s.put(slot + 1, s.node(Shuffle(slot, slot + 1, c, d, hi)))
    }
    PackedShift(kind, dst, src) => {
      let slot = XMM + dst * 2
      let count = if src is Imm(n) {
        s.lit(n)
      } else {
        s.read_vector(src, true).0
      }
      let valid = s.bin(Lt, count, s.lit(w.to_uint64()))
      let n = s.node(Select(valid, count, s.lit((w - 1).to_uint64())))
      for i in 0..<2 {
        let value = s.node(PackedShift(kind, w, slot + i, n))
        s.put(
          slot + i,
          if kind == Arithmetic {
            value
          } else {
            s.node(Select(valid, value, s.lit(0UL)))
          },
        )
      }
    }
    PackedOp(op, dst, src) => {
      let (lo, hi) = s.read_vector(src, true)
      let slot = XMM + 2 * dst
      s.put(slot, s.node(Lanes(op, w, slot, lo)))
      s.put(slot + 1, s.node(Lanes(op, w, slot + 1, hi)))
    }
    VectorMove(dst, src, aligned) => s.vector(dst, src, aligned)
  }
  if !branches {
    s.put(PC, s.lit(next))
  }
  s.rmw = None
  s
}
