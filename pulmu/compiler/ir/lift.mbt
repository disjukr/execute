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
  let address = self.node(
    Check(
      if native == 32 {
        self.segment(sp, SS)
      } else {
        sp
      },
      bytes,
      false,
      true,
    ),
  )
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
  let address = self.node(
    Check(
      if native == 32 {
        self.segment(self.trim(SP, 32), SS)
      } else {
        SP
      },
      bytes,
      false,
      false,
    ),
  )
  // Keep the read next to its check so a scalar POP or RET can use
  // one outlined access. Both writes still commit simultaneously.
  let value = self.node(Load(address, 0, bytes))
  let sp = self.bin(Add, SP, self.lit((bytes + extra).to_uint64()))
  self.put(SP, self.trim(sp, native))
  value
}

///|
/// PUSHA saves the original (E)SP. POPA skips the corresponding
/// word without reading it. Keep a check for each stack access so
/// wrapping, SS translation and the first fault follow guest order.
fn Step::stack_all(s : Step, pop : Bool, width : Int32) -> Unit {
  let bytes = width / 8
  let mut sp = SP
  for i in 0..<8 {
    if !pop {
      sp = s.trim(s.bin(Sub, sp, s.lit(bytes.to_uint64())), 32)
      let address = s.node(Check(s.segment(sp, SS), bytes, false, true))
      s.stores.push({ address, offset: 0, bytes, value: i, })
    } else {
      let reg = 7 - i
      if reg != SP {
        let p = s.segment(s.trim(sp, 32), SS)
        let address = s.node(Check(p, bytes, false, false))
        s.write(Reg(reg), s.node(Load(address, 0, bytes)), width)
      }
      sp = s.trim(s.bin(Add, sp, s.lit(bytes.to_uint64())), 32)
    }
  }
  s.put(SP, sp)
}

///|
pub fn lift(
  ins : @x86.Instruction,
  pc : UInt64,
  long_mode~ : Bool = true,
) -> Step {
  lift_into(ins, pc, long_mode, StepBuffer::new())
}

///|
fn lift_into(
  ins : @x86.Instruction,
  pc : UInt64,
  long_mode : Bool,
  buffer : StepBuffer,
) -> Step {
  let native = if long_mode { 64 } else { 32 }
  let next = (pc + ins.len.to_uint64()) & mask(native)
  let event : @x86.Event? = match ins.op {
    System(kind) => Some(kind)
    FarJump(_)
    | FarImmediate(_, _)
    | FarReturn(_, _)
    | SegmentStack(_, true)
    | SegmentMove(_, _, true) => Some(SegmentChange)
    _ => None
  }
  let branches = event is Some(_) ||
    ins.op
    is (Ud2
    | Jump(_)
    | JumpIf(_, _)
    | CountBranch(_, _)
    | Indirect(_, _)
    | Call(_)
    | Ret(_)) ||
    (ins.op is StringOp(_, _, _, rep) && rep != 0)
  let s : Step = {
    nodes: buffer.nodes,
    writes: buffer.writes,
    stores: buffer.stores,
    pc,
    next,
    branches,
    x87: None,
    rmw: None,
    event,
    barrier: ins.locked || ins.op is Fence,
  }
  let w = ins.bits
  fn target(delta : Int32) -> Int32 {
    s.code_address(
      (next + delta.to_int64().reinterpret_as_uint64()) & mask(native),
    )
  }
  fn near_target(dest : Int32) -> Unit {
    if native == 32 {
      let bias = s.bin(Shr, CODE_SELECTORS, s.lit(32UL))
      let invalid = s.bin(Lt, s.lit(0xffffffffUL), s.bin(Add, dest, bias))
      ignore(s.node(TrapIf(invalid, 18)))
    } else {
      // Both canonical halves fit in one unsigned 48-bit range after
      // biasing. Validate before CALL pushes or RET commits the pop.
      let biased = s.bin(Add, dest, s.lit(0x800000000000UL))
      ignore(s.node(TrapIf(s.bin(Shr, biased, s.lit(48UL)), 18)))
    }
  }
  match ins.op {
    Nop | Fence => ()
    // An intentional invalid-opcode fault is a terminal instruction.
    // Its own PC, not the next byte, belongs in the exception record.
    Ud2 => ignore(s.node(TrapIf(s.lit(1UL), 23)))
    StringOp(kind, ab, seg, rep) =>
      s.string_op(kind, ab, seg, rep, w, long_mode)
    Direction(backwards) =>
      s.put(
        REST,
        if backwards {
          s.bin(Or, REST, s.lit(0x400UL))
        } else {
          s.bin(And, REST, s.lit(0x400UL.lnot()))
        },
      )
    DecimalAdjust(ascii, subtract) => s.decimal_adjust(ascii, subtract)
    AdjustRadix(divide, base) => s.adjust_radix(divide, base)
    Salc => s.write(Reg(0), s.bin(Sub, s.lit(0UL), CF), 8)
    Emms => s.put(FTW, s.lit(65535UL))
    Mmx(dst, src, kind) => {
      s.enter_mmx()
      if kind is Some(op) {
        s.write(dst, s.node(Lanes(op, w, s.read(dst, 64), s.read(src, 64))), 64)
      } else {
        s.write(dst, s.read(src, w), w)
      }
    }
    WaitFpu => s.fp_wait()
    ReadXcr => {
      // XCR0 enables the x87, SSE and YMM state components of our frame.
      // There is no XGETBV1 support. Only the low 32 bits select the XCR.
      ignore(s.node(TrapIf(s.trim(1, 32), 18)))
      s.put(0, s.lit(7UL))
      s.put(2, s.lit(0UL))
    }
    X87(op, opcode) => s.fpu(op, opcode, w, long_mode)
    FloatControl(mem, load, simd) => {
      if !simd && load {
        s.fp_wait()
      }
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
      // INTO raises a trap at the following instruction. With OF
      // clear, retire normally and skip delivery of the event.
      if kind == InterruptOverflow {
        ignore(s.node(SkipIfZero(OF, next)))
      }
      if kind == Syscall {
        s.put(1, s.code_address(next))
        s.put(11, s.flags())
      }
      s.put(PC, s.code_address(next))
    }
    Xlat(addr) => {
      // AL is unsigned and participates in address-size wrapping before
      // the segment base is applied. A fault must leave AL untouched.
      let p = s.address(addr, delta=Some(s.trim(0, 8)))
      let ptr = s.node(Check(p, 1, false, false))
      s.write(Reg(0), s.node(Load(ptr, 0, 1)), 8)
    }
    MoveOffset(offset, segment, store) => {
      let addr = s.segment(s.lit(offset), segment)
      let ptr = s.node(Check(addr, w / 8, false, store))
      if store {
        s.stores.push({
          address: ptr,
          offset: 0,
          bytes: w / 8,
          value: s.read(Reg(0), w),
        })
      } else {
        s.write(Reg(0), s.node(Load(ptr, 0, w / 8)), w)
      }
    }
    Move(dst, src) => s.write(dst, s.read(src, w), w)
    Extend(dst, src, from, signed) => {
      let v = if signed {
        // The extension consumes exactly the low field. Preserve the
        // original access width for memory and the offset of AH..BH.
        let value = match src {
          Reg(r) => r
          High(r) => s.bin(Shr, r, s.lit(8UL))
          _ => s.read(src, from)
        }
        s.node(SignExtend(value, from))
      } else {
        s.read(src, from)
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
    ComparePair(addr) => s.compare_pair(addr, w)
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
    Binary(kind, dst, src) if src is Mem(_) && dst is (Reg(_) | High(_)) => {
      // Keep an invariant source check ahead of any narrowing of the
      // loop-carried register. Reading the register cannot fault.
      let right = s.read(src, w)
      s.alu(kind, dst, s.read(dst, w), right, w)
    }
    Binary(kind, dst, src) => {
      let left = s.read(dst, w, write=!(kind is (Cmp | Test)))
      let right = if dst is (Reg(_) | High(_)) && dst == src {
        left
      } else {
        s.read(src, w)
      }
      s.alu(kind, dst, left, right, w)
    }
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
    MoveSwap(dst, src) => s.write(dst, s.node(ByteSwap(s.read(src, w), w)), w)
    AdjustPrivilege(dst, src) => {
      // ARPL checks write permission only when it raises the RPL.
      // The other path commits ZF and PC without a store or lock.
      let old = s.read(dst, 16)
      let requested = s.trim(s.read(src, 16), 2)
      let unchanged = s.bin(
        Eq,
        s.bin(Lt, s.trim(old, 2), requested),
        s.lit(0UL),
      )
      ignore(
        s.node(
          CommitIf(unchanged, [(PC, s.code_address(next)), (ZF, s.lit(0UL))]),
        ),
      )
      let value = s.bin(Or, s.bin(And, old, s.lit(0xfffcUL)), requested)
      s.write(dst, value, 16)
      s.put(ZF, s.lit(1UL))
    }
    SetIf(cc, dst) => s.write(dst, s.condition(cc), w)
    MoveIf(cc, dst, src) => {
      // CMOV faults on a bad source even when the condition is false.
      let value = s.read(src, w)
      s.write(dst, s.node(Select(s.condition(cc), value, s.read(dst, w))), w)
    }
    FarJump(addr) => {
      let ptr = s.node(Check(s.address(addr), w / 8 + 2, false, false))
      let target = s.node(Load(ptr, 0, w / 8))
      let cs = s.node(Load(ptr, w / 8, 2))
      s.change_code(target, cs)
    }
    FarImmediate(target, cs) =>
      s.change_code(s.lit(target), s.lit(cs.to_uint64()))
    FarReturn(pop, iret) => s.far_return(w, pop, iret, native)
    SegmentStack(seg, pop) =>
      if pop {
        s.put(SEGMENTS + seg, s.trim(s.pop(w / 8, 0, native), 16))
        s.put(PC, s.code_address(next))
      } else {
        s.push(SEGMENTS + seg, w / 8, native)
      }
    SegmentMove(seg, op, load) =>
      if load {
        s.put(SEGMENTS + seg, s.read(op, 16))
        s.put(PC, s.code_address(next))
      } else {
        s.write(op, SEGMENTS + seg, w)
      }
    FlagMove(load, stack) =>
      if load {
        let v = if stack { s.pop(w / 8, 0, native) } else { s.read(High(0), 8) }
        s.restore_flags(v, w, false)
      } else {
        let v = s.bin(Or, s.bin(And, s.flags(), s.lit(0xfcffffUL)), s.lit(2UL))
        if stack {
          s.push(v, w / 8, native)
        } else {
          s.write(High(0), v, 8)
        }
      }
    CarryFlag(value) =>
      s.put(
        CF,
        if value < 0 {
          s.bin(Xor, CF, s.lit(1UL))
        } else {
          s.lit(value.to_uint64())
        },
      )
    StackAll(pop) => s.stack_all(pop, w)
    Leave => {
      let bp = s.trim(5, native)
      let ptr = s.node(
        Check(
          if native == 32 {
            s.segment(bp, SS)
          } else {
            bp
          },
          w / 8,
          false,
          false,
        ),
      )
      s.write(Reg(5), s.node(Load(ptr, 0, w / 8)), w)
      s.write(Reg(SP), s.bin(Add, bp, s.lit((w / 8).to_uint64())), native)
    }
    Jump(delta) => s.put(PC, target(delta))
    JumpIf(cc, delta) =>
      s.put(
        PC,
        s.node(Select(s.condition(cc), target(delta), s.code_address(next))),
      )
    CountBranch(kind, delta) => {
      // JCXZ tests without writing. LOOPcc reads the old ZF and
      // decrements with address-size wrapping, preserving every flag.
      let zero = s.lit(0UL)
      let take = if kind == 3 {
        s.bin(Eq, s.trim(1, w), zero)
      } else {
        let n = s.trim(s.bin(Sub, 1, s.lit(1UL)), w)
        s.write(Reg(1), n, w)
        let more = s.bin(Lt, zero, n)
        if kind == 2 {
          more
        } else {
          s.bin(And, more, s.condition(if kind == 0 { 5 } else { 4 }))
        }
      }
      s.put(PC, s.node(Select(take, target(delta), s.code_address(next))))
    }
    Call(delta) => {
      let dest = target(delta)
      near_target(dest)
      s.push(s.code_address(next), w / 8, native)
      s.put(PC, dest)
    }
    Indirect(src, call) => {
      let dest = s.read(src, w)
      if call || native == 64 {
        near_target(dest)
      }
      if call {
        s.push(s.code_address(next), w / 8, native)
      }
      s.put(PC, dest)
    }
    Ret(pop) => {
      let dest = s.pop(w / 8, pop, native)
      near_target(dest)
      s.put(PC, dest)
    }
    Push(src) => s.push(s.read(src, w), w / 8, native)
    Pop(dst) => {
      let value = s.pop(w / 8, 0, native)
      if dst is Mem(addr) && addr.base == SP {
        // The destination uses the post-increment stack pointer.
        let p = s.address(addr, delta=Some(s.lit((w / 8).to_uint64())))
        let address = s.node(Check(p, w / 8, false, true))
        s.stores.push({ address, offset: 0, bytes: w / 8, value, })
      } else {
        s.write(dst, value, w)
      }
    }
    Convert(dst, src, from, to, n, truncate) => {
      s.convert(dst, src, from, to, n, truncate)
      s.finish_sse()
    }
    CompareFloat(dst, src, quiet) => s.compare_float(dst, src, w, quiet)
    Dot(dst, src, keep) => {
      s.dot(dst, src, keep, w)
      s.finish_sse()
    }
    HorizontalFloat(dst, src, op) => {
      s.horizontal_float(dst, src, op, w)
      s.finish_sse()
    }
    RoundFloat(dst, src, mode, scalar) => {
      s.round_float(dst, src, mode, w, scalar)
      s.finish_sse()
    }
    FloatMath(op, dst, src, scalar) => {
      s.float_math(op, dst, src, w, scalar)
      s.finish_sse()
    }
    ScalarMove(dst, src, clear) => s.scalar_move(dst, src, w, clear)
    ExtractLane(dst, src, lane) => {
      let offset = lane * w
      let source = match src {
        Xmm(i) => XMM + 2 * i + ((offset >> 6) & 1)
        _ => {
          s.enter_mmx()
          s.read(src, 64)
        }
      }
      let value = s.trim(
        s.bin(Shr, source, s.lit((offset & 63).to_uint64())),
        w,
      )
      s.write(dst, value, if dst is Reg(_) { 64 } else { w })
    }
    InsertLane(dst, src, lane) => {
      if dst is Mm(_) {
        s.enter_mmx()
      }
      let offset = lane * w
      let shift = offset & 63
      let slot = match dst {
        Xmm(i) => XMM + 2 * i + ((offset >> 6) & 1)
        _ => s.read(dst, 64)
      }
      let value = s.bin(Shl, s.read(src, w), s.lit(shift.to_uint64()))
      let merged = s.bin(
        Or,
        s.bin(And, slot, s.lit((mask(w) << shift).lnot())),
        value,
      )
      if dst is Mm(_) {
        s.write(dst, merged, 64)
      } else {
        s.put(slot, merged)
      }
    }
    MoveHalf(Xmm(dst), src, high) => {
      let value = match src {
        Xmm(i) => XMM + i * 2 + (if high { 0 } else { 1 })
        _ => s.read(src, 64)
      }
      s.put(XMM + 2 * dst + (if high { 1 } else { 0 }), value)
    }
    MoveHalf(dst, Xmm(src), high) =>
      s.write(dst, XMM + 2 * src + (if high { 1 } else { 0 }), 64)
    MoveHalf(_, _, _) => abort("invalid half move")
    DupLow(dst, src) => {
      let value = s.read(src, 64)
      s.put(XMM + 2 * dst, value)
      s.put(XMM + 2 * dst + 1, value)
    }
    Narrow(Xmm(dst), src, signed) => {
      let slot = XMM + dst * 2
      let (lo, hi) = s.read_vector(src, true)
      s.put(slot, s.node(Narrow(w, signed, slot, slot + 1)))
      s.put(slot + 1, s.node(Narrow(w, signed, lo, hi)))
    }
    Narrow(dst, src, signed) => {
      s.enter_mmx()
      let value = s.node(Narrow(w, signed, s.read(dst, 64), s.read(src, 64)))
      s.write(dst, value, 64)
    }
    Crc32(dst, src) => {
      let z = s.lit(0UL)
      let sum = s.node(
        Assist(512 + w, s.read(dst, 32), z, s.read(src, w), z, z, z),
      )
      s.write(dst, sum, 32)
    }
    CompareText(dst, src, code) => s.compare_text(dst, src, code, w)
    MoveMask(dst, Xmm(src)) =>
      s.put(dst, s.node(MoveMask(w, XMM + src * 2, XMM + src * 2 + 1)))
    MoveMask(dst, src) => {
      s.enter_mmx()
      s.put(dst, s.node(MoveMask(w, s.read(src, 64), s.lit(0UL))))
    }
    Shuffle(Xmm(dst), src, lo, hi) => {
      let slot = XMM + dst * 2
      let (c, d) = if src is Imm(_) {
        let zero = s.lit(0UL)
        (zero, zero)
      } else {
        s.read_vector(src, true)
      }
      s.put(slot, s.select_bytes(slot, slot + 1, c, d, lo))
      s.put(slot + 1, s.select_bytes(slot, slot + 1, c, d, hi))
    }
    Shuffle(dst, src, lo, _) => {
      s.enter_mmx()
      let a = s.read(dst, 64)
      let b = s.read(src, w)
      s.write(dst, s.select_bytes(a, a, b, b, lo), 64)
    }
    PackedShift(kind, dst, src) => {
      let count = if dst is Mm(_) {
        s.enter_mmx()
        s.read(src, 64)
      } else if src is Imm(n) {
        s.lit(n)
      } else {
        s.read_vector(src, true).0
      }
      let valid = s.bin(Lt, count, s.lit(w.to_uint64()))
      let n = s.node(Select(valid, count, s.lit((w - 1).to_uint64())))
      fn shifted(input : Int32) -> Int32 {
        let value = s.node(PackedShift(kind, w, input, n))
        if kind == Arithmetic {
          value
        } else {
          s.node(Select(valid, value, s.lit(0UL)))
        }
      }
      if dst is Xmm(i) {
        let slot = XMM + i * 2
        s.put(slot, shifted(slot))
        s.put(slot + 1, shifted(slot + 1))
      } else {
        s.write(dst, shifted(s.read(dst, 64)), 64)
      }
    }
    Blend(dst, src) => s.blend(dst, src, w)
    Widen(dst, src, from, signed) => s.widen(dst, src, from, w, signed)
    TestVector(dst, src) => s.test_vector(dst, src)
    MinPosition(dst, src) => s.min_position(dst, src)
    InsertFloat(dst, src, mode) => s.insert_float(dst, src, mode)
    AlignRight(dst, src, n) => s.align_right(dst, src, n)
    Supplemental(op, dst, src) => s.supplemental(op, dst, src, w)
    MultipleSad(dst, src, control) => s.multiple_sad(dst, src, control)
    AlignMmx(dst, src, n) => {
      s.enter_mmx()
      let a = s.read(dst, 64)
      let b = s.read(src, 64)
      let shift = s.lit(((n & 7) * 8).to_uint64())
      let v = if n >= 16 {
        s.lit(0UL)
      } else if n >= 8 {
        s.bin(Shr, a, shift)
      } else if n == 0 {
        b
      } else {
        s.bin(
          Or,
          s.bin(Shr, b, shift),
          s.bin(Shl, a, s.lit((64 - 8 * n).to_uint64())),
        )
      }
      s.write(dst, v, 64)
    }
    Swizzle(Xmm(dst), src) => {
      let a = XMM + 2 * dst
      let (lo, hi) = s.read_vector(src, true)
      s.put(a, s.node(Swizzle(a, a + 1, lo)))
      s.put(a + 1, s.node(Swizzle(a, a + 1, hi)))
    }
    Swizzle(dst, src) => {
      s.enter_mmx()
      let a = s.read(dst, 64)
      s.write(dst, s.node(Swizzle(a, a, s.read(src, 64))), 64)
    }
    PackedOp(op, dst, src) => {
      let (lo, hi) = s.read_vector(src, true)
      let slot = XMM + 2 * dst
      s.packed_halves(op, w, slot, slot, lo, hi)
    }
    VectorMove(dst, src, aligned) => s.vector(dst, src, aligned)
    Vex(op, dst, left, src, wide) => s.vex(op, dst, left, src, wide, w)
    Vzero(all) => {
      let zero = s.lit(0UL)
      let words = if long_mode { 32 } else { 16 }
      for i in 0..<words {
        if all {
          s.put(XMM + i, zero)
        }
        s.put(YMM_HIGH + i, zero)
      }
    }
  }
  if !branches {
    s.put(PC, s.code_address(next))
  }
  s.rmw = None
  s
}

///|
/// CMPXCHG8B and CMPXCHG16B perform a write cycle even on mismatch.
/// Translate both words together before loading or publishing either.
fn Step::compare_pair(s : Step, addr : @x86.Address, w : Int32) -> Unit {
  let bits = w / 2
  let bytes = bits / 8
  let ptr = s.node(Check(s.address(addr), w / 8, w == 128, true))
  let lo = s.node(Load(ptr, 0, bytes))
  let hi = s.node(Load(ptr, bytes, bytes))
  let low_eq = s.bin(Eq, lo, s.trim(0, bits))
  let high_eq = s.bin(Eq, hi, s.trim(2, bits))
  let ok = s.bin(And, low_eq, high_eq)
  s.put(ZF, ok)
  s.put(0, s.node(Select(ok, 0, lo)))
  s.put(2, s.node(Select(ok, 2, hi)))
  s.stores.push({
    address: ptr,
    offset: 0,
    bytes,
    value: s.node(Select(ok, 3, lo)),
  })
  s.stores.push({
    address: ptr,
    offset: bytes,
    bytes,
    value: s.node(Select(ok, 1, hi)),
  })
}
