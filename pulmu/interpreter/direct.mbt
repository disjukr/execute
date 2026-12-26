// SPDX-License-Identifier: MIT

///|
priv enum Direct {
  Graph
  Faulted
  FallThrough
  Fixed
  Indirect
  Returned
}

///|
fn offset(
  v : FixedArray[UInt64],
  a : @x86.Address,
  next : UInt64,
  lea : Bool,
) -> UInt64 {
  let mut n = a.displacement.to_int64().reinterpret_as_uint64()
  if a.base >= 0 {
    n += if a.base == @ir.PC { next } else { v[a.base] }
  }
  if a.index >= 0 {
    n += v[a.index] << a.shift
  }
  n = n & @ir.mask(a.address_bits)
  if lea {
    return n
  }
  match a.segment {
    Flat => n
    ES => n + v[@ir.DATA_BASES]
    CS => n + v[@ir.DATA_BASES + 1]
    SS => n + v[@ir.DATA_BASES + 2]
    DS => n + v[@ir.DATA_BASES + 3]
    FS => n + v[@ir.FS_BASE]
    GS => n + v[@ir.GS_BASE]
  }
}

///|
fn taken(v : FixedArray[UInt64], cc : Int32) -> Bool {
  let n = match cc >> 1 {
    0 => v[@ir.OF]
    1 => v[@ir.CF]
    2 => v[@ir.ZF]
    3 => v[@ir.CF] | v[@ir.ZF]
    4 => v[@ir.SF]
    5 => v[@ir.PF]
    6 => v[@ir.SF] ^ v[@ir.OF]
    _ => v[@ir.ZF] | (v[@ir.SF] ^ v[@ir.OF])
  }
  n != (cc & 1).to_uint64()
}

///|
fn Cpu::put_word(
  self : Cpu,
  bus : Bus,
  addr : UInt64,
  width : Int32,
  value : UInt64,
) -> Bool {
  if bus.access is Some(access) {
    match access(bus.frame, addr, -width, value, self.values) {
      0UL => return true
      1UL => {
        self.stop = CodeChanged
        return true
      }
      8UL => {
        self.stop = WriteFault(addr)
        return false
      }
      _ => () // Split operand. Check both translations before writing.
    }
  }
  let p = self.translate(bus, @ir.SLOTS, addr, width, true)
  if p == @mmu.MISS {
    return false
  }
  self.values[@ir.SLOTS] = p
  self.acquire(bus, @ir.SLOTS)
  self.bus_store(bus, @ir.SLOTS, 0, width, value)
  self.release()
  true
}

///|
fn Cpu::word(self : Cpu, bus : Bus, addr : UInt64, width : Int32) -> UInt64 {
  if bus.access is Some(access) {
    match access(bus.frame, addr, width, 0UL, self.values) {
      0UL => return self.values[@ir.SLOTS]
      7UL => {
        self.stop = ReadFault(addr)
        return 0UL
      }
      _ => () // Split operand.
    }
  }
  let p = self.translate(bus, @ir.SLOTS, addr, width, false)
  if p == @mmu.MISS {
    return 0UL
  }
  self.values[@ir.SLOTS] = p
  self.read_operand(bus, @ir.SLOTS, 0, width, false)
}

///|
/// Reads are ordered before the stack write of an indirect call.
/// Both use the usual bus protocol, including split operands.
#inline
fn Cpu::source(
  self : Cpu,
  bus : Bus,
  src : @x86.Operand,
  bits : Int32,
  next : UInt64,
) -> UInt64 {
  let v = self.values
  match src {
    Reg(i) => v[i] & @ir.mask(bits)
    High(i) => (v[i] >> 8) & 255UL
    Imm(n) => n & @ir.mask(bits)
    Mem(a) => self.word(bus, offset(v, a, next, false), bits / 8)
    Xmm(_) | Mm(_) => abort("non-integer operand")
  }
}

///|
#inline
fn write_gpr(v : FixedArray[UInt64], i : Int32, w : Int32, n : UInt64) -> Unit {
  let mask = @ir.mask(w)
  v[i] = if w >= 32 { n & mask } else { (v[i] & mask.lnot()) | (n & mask) }
}

///|
#inline
fn write_field(
  v : FixedArray[UInt64],
  i : Int32,
  w : Int32,
  high : Bool,
  n : UInt64,
) -> Unit {
  if high {
    v[i] = (v[i] & 0xff00UL.lnot()) | ((n & 255UL) << 8)
  } else {
    write_gpr(v, i, w, n)
  }
}

///|
/// Read both aliases before updating either one. XCHG AL,AH is
/// two independent field writes to a single architectural register.
fn exchange_fields(
  v : FixedArray[UInt64],
  a : Int32,
  ah : Bool,
  b : Int32,
  bh : Bool,
  w : Int32,
) -> Unit {
  let x = v[a] >> (ah.to_int() * 8)
  let y = v[b] >> (bh.to_int() * 8)
  write_field(v, a, w, ah, y)
  write_field(v, b, w, bh, x)
}

///|
#inline
fn set_szp(v : FixedArray[UInt64], r : UInt64, w : Int32) -> Unit {
  v[@ir.PF] = (((r & 255UL).popcnt() & 1) == 0).to_uint64()
  v[@ir.SF] = r >> (w - 1)
  v[@ir.ZF] = (r == 0UL).to_uint64()
}

///|
#inline
fn binary_result(op : @x86.Alu, a : UInt64, b : UInt64) -> UInt64 {
  match op {
    And | Test => a & b
    Or => a | b
    Xor => a ^ b
    Add => a + b
    _ => a - b
  }
}

///|
#inline
fn binary(
  v : FixedArray[UInt64],
  op : @x86.Alu,
  i : Int32,
  w : Int32,
  a : UInt64,
  rhs : UInt64,
) -> Unit {
  let mask = @ir.mask(w)
  let b = rhs & mask
  let r = binary_result(op, a, b) & mask
  if i >= 0 && !(op is (Cmp | Test)) {
    v[i] = if w >= 32 { r } else { (v[i] & mask.lnot()) | r }
  }
  set_szp(v, r, w)
  if op is (Cmp | Sub | Add) {
    let sub = !(op is Add)
    v[@ir.CF] = (if sub { a < b } else { r < a }).to_uint64()
    v[@ir.AF] = @ir.auxiliary(a, b, r)
    v[@ir.OF] = @ir.overflow(a, b, r, w - 1, sub)
  } else {
    clear_carries(v)
  }
}

///|
priv enum FlagUse {
  AllFlags
  OnlyCarry
  NoFlags
}

///|
/// ADC/SBB always consume the old carry. A preceding ordinary ALU
/// instruction can also use this path if only its carry is needed.
fn carry_alu(
  v : FixedArray[UInt64],
  op : @x86.Alu,
  dst : Int32,
  rhs : UInt64,
  w : Int32,
  demand : FlagUse,
) -> Unit {
  let mask = @ir.mask(w)
  let a = v[dst] & mask
  let b = rhs & mask
  let cin = if op is (Adc | Sbb) { v[@ir.CF] } else { 0UL }
  let sub = op is (Sub | Cmp | Sbb)
  let value = match op {
    Adc => a + b + cin
    Sbb => a - b - cin
    _ => binary_result(op, a, b)
  }
  let r = value & mask
  if !(op is (Cmp | Test)) {
    write_gpr(v, dst, w, r)
  }
  if demand is NoFlags {
    return
  }
  v[@ir.CF] = if sub {
    @flags.borrow(a, b, cin != 0UL).to_uint64()
  } else if op is (Add | Adc) {
    @flags.carry(a, b, mask, cin != 0UL).to_uint64()
  } else {
    0UL
  }
  if demand is AllFlags {
    set_szp(v, r, w)
    v[@ir.AF] = @ir.auxiliary(a, b, r)
    v[@ir.OF] = @ir.overflow(a, b, r, w - 1, sub)
  }
}

///|
#inline
fn clear_carries(v : FixedArray[UInt64]) -> Unit {
  v[@ir.CF] = 0UL
  v[@ir.AF] = 0UL
  v[@ir.OF] = 0UL
}

///|
/// IMUL with a destination register needs only the low half and the
/// overflow bit. Use unsigned magnitudes for 64 bits, including INT64_MIN.
fn signed_product(
  v : FixedArray[UInt64],
  i : Int32,
  a : UInt64,
  b : UInt64,
  w : Int32,
) -> Unit {
  let sign = 1UL << (w - 1)
  let x = (a ^ sign) - sign
  let y = (b ^ sign) - sign
  let product = x * y
  let overflow = if w == 64 {
    let ax = if x >= sign { 0UL - x } else { x }
    let ay = if y >= sign { 0UL - y } else { y }
    let bound = if (x ^ y) >= sign { sign } else { sign - 1UL }
    ay != 0UL && ax > bound / ay
  } else {
    ((product & @ir.mask(w)) ^ sign) - sign != product
  }
  write_gpr(v, i, w, product)
  v[@ir.CF] = overflow.to_uint64()
  v[@ir.OF] = v[@ir.CF]
}

///|
/// The versioned adapter takes an XMM slot number for a full-width
/// transfer. Split operands still use the lifted two-page checks.
fn Cpu::wide_move(
  self : Cpu,
  bus : Bus,
  addr : UInt64,
  aligned : Bool,
  slot : Int32,
  store : Bool,
) -> Direct {
  if aligned && (addr & 15UL) != 0UL {
    self.stop = Unaligned(addr)
    return Faulted
  }
  guard bus.access is Some(access) else { return Graph }
  let width = if store { -16 } else { 16 }
  match access(bus.frame, addr, width, slot.to_uint64(), self.values) {
    0UL => FallThrough
    1UL => {
      self.stop = CodeChanged
      FallThrough
    }
    7UL | 8UL => {
      self.stop = if store { WriteFault(addr) } else { ReadFault(addr) }
      Faulted
    }
    _ => Graph
  }
}

///|
#inline
fn Cpu::push(self : Cpu, bus : Bus, value : UInt64) -> Bool {
  let sp = self.values[@ir.SP] - 8UL
  if !self.put_word(bus, sp, 8, value) {
    return false
  }
  self.values[@ir.SP] = sp
  true
}

///|
#inline
fn Cpu::pop(self : Cpu, bus : Bus, dst : Int32, extra : Int32) -> Bool {
  let v = self.values
  let n = self.word(bus, v[@ir.SP], 8)
  if self.stop is ReadFault(_) {
    return false
  }
  v[@ir.SP] += (8 + extra).to_uint64()
  v[dst] = n
  true
}

///|
#inline
fn unary(v : FixedArray[UInt64], op : @x86.Alu, i : Int32, w : Int32) -> Unit {
  let mask = @ir.mask(w)
  let x = v[i] & mask
  if op is Not {
    write_gpr(v, i, w, x ^ mask)
  } else {
    let a = if op is Neg { 0UL } else { x }
    let b = if op is Neg { x } else { 1UL }
    let sub = !(op is Inc)
    let r = (if sub { a - b } else { a + b }) & mask
    write_gpr(v, i, w, r)
    set_szp(v, r, w)
    if op is Neg {
      v[@ir.CF] = (x != 0UL).to_uint64()
    }
    v[@ir.AF] = @ir.auxiliary(a, b, r)
    v[@ir.OF] = @ir.overflow(a, b, r, w - 1, sub)
  }
}

///|
fn shift(
  v : FixedArray[UInt64],
  kind : @x86.ShiftKind,
  i : Int32,
  w : Int32,
  raw : UInt64,
) -> Unit {
  let mask = @ir.mask(w)
  let x = v[i] & mask
  let n = raw.to_int() & (if w == 64 { 63 } else { 31 })
  if n == 0 {
    // The destination is still written, including EAX zero extension.
    write_gpr(v, i, w, x)
  } else {
    let sign = 1UL << (w - 1)
    let src = if kind is Arithmetic { (x ^ sign) - sign } else { x }
    let r = match kind {
      Left => (x << n) & mask
      Arithmetic =>
        (src.reinterpret_as_int64() >> n).reinterpret_as_uint64() & mask
      _ => x >> n
    }
    let carry = if kind is Left {
      if n > w {
        0UL
      } else {
        (x >> (w - n)) & 1UL
      }
    } else {
      (src >> (n - 1)) & 1UL
    }
    write_gpr(v, i, w, r)
    set_szp(v, r, w)
    v[@ir.CF] = carry
    v[@ir.OF] = if n == 1 {
      v[@ir.SF] ^ (if kind is Left { carry } else { x >> (w - 1) })
    } else {
      0UL
    }
    v[@ir.AF] = 0UL
  }
}

///|
/// As with the lifted TrapIf, an unmasked exception stops before
/// either the destination or the sticky status is committed.
#inline
fn Cpu::sse_status(
  self : Cpu,
  pc : UInt64,
  control : UInt64,
  status : UInt64,
) -> Bool {
  if (status & ((control >> 7) ^ 63UL)) != 0UL {
    self.stop = Trap(19, pc)
    return false
  }
  self.values[@ir.MXCSR] = control | status
  true
}

///|
/// Source is an XMM pair or a checked memory snapshot. On a rejected
/// SIMD guard, use the original bits even if another thread writes them.
#inline
fn Cpu::packed_math(
  self : Cpu,
  bus : Bus,
  pc : UInt64,
  op : Int32,
  dst : Int32,
  src : Int32,
) -> Bool {
  let v = self.values
  let control = v[@ir.MXCSR]
  // Round to nearest, masked inexact and already sticky.
  if (control & 0x7020UL) == 0x1020UL &&
    bus.packed is Some(apply) &&
    apply(op, dst, src, v) != 0 {
    return true
  }
  self.precise_packed(pc, op, dst, src, control)
}

///|
fn Cpu::precise_packed(
  self : Cpu,
  pc : UInt64,
  op : Int32,
  dst : Int32,
  src : Int32,
  control : UInt64,
) -> Bool {
  let v = self.values
  let left = if op == @fp.SQRT { src } else { dst }
  let (lo, hi, status) = eval_float4(
    op,
    v[left],
    v[left + 1],
    v[src],
    v[src + 1],
    control,
  )
  if !self.sse_status(pc, control, status) {
    return false
  }
  v[dst] = lo
  v[dst + 1] = hi
  true
}

///|
fn Cpu::scalar_math(
  self : Cpu,
  pc : UInt64,
  desc : Int32,
  dest : Int32,
  mask : UInt64,
  a : UInt64,
  b : UInt64,
) -> Bool {
  let v = self.values
  let control = v[@ir.MXCSR]
  let ordinary = @fp.sticky_result(desc, a, b, control)
  let result = if ordinary != 0xffffffffffffffffUL {
    ordinary
  } else {
    let (bits, meta) = @fp.apply(desc, a, 0UL, b, 0UL, control)
    if !self.sse_status(pc, control, meta >> 16) {
      return false
    }
    bits
  }
  v[dest] = (v[dest] & mask.lnot()) | (result & mask)
  true
}

///|
/// SHUFPS, SHUFPD, PSHUFD and some unpacks only permute whole dwords.
/// Verify the byte selectors before resolving them to frame lanes.
fn dword_lanes(
  dst : Int32,
  src : Int32,
  lo : UInt64,
  hi : UInt64,
) -> (Int32, Int32, Int32, Int32)? {
  fn dwords(mask : UInt64) -> Bool {
    let starts = mask & 0x0000001c0000001cUL
    mask == starts * 0x01010101UL + 0x0302010003020100UL
  }
  guard dwords(lo) && dwords(hi) else { return None }
  fn lane(mask : UInt64) -> Int32 {
    let index = (mask.to_int() >> 2) & 7
    let reg = if index < 4 { dst } else { src }
    @ir.XMM * 2 + reg * 4 + (index & 3)
  }
  Some((lane(lo), lane(lo >> 32), lane(hi), lane(hi >> 32)))
}

///|
fn shuffle_dwords(
  v : FixedArray[UInt64],
  slot : Int32,
  a : Int32,
  b : Int32,
  c : Int32,
  d : Int32,
) -> Unit {
  fn pair(x : Int32, y : Int32) -> UInt64 {
    let lo = v[x >> 1] >> ((x & 1) * 32)
    let hi = v[y >> 1] >> ((y & 1) * 32)
    (lo & 0xffffffffUL) | (hi << 32)
  }
  // Either half may read the old destination.
  let first = pair(a, b)
  let second = pair(c, d)
  v[slot] = first
  v[slot + 1] = second
}

///|
/// Common Win64 warmup instructions need no graph. Commit registers
/// only after every faulting operand has succeeded.
fn Cpu::direct(
  self : Cpu,
  bus : Bus,
  ins : @x86.Instruction,
  next : UInt64,
) -> Direct {
  if ins.locked {
    return Graph
  }
  let v = self.values
  let w = ins.bits
  match ins.op {
    Nop => ()
    Jump(delta) => {
      v[@ir.PC] = next + delta.to_int64().reinterpret_as_uint64()
      return Fixed
    }
    JumpIf(cc, delta) => {
      v[@ir.PC] = if taken(v, cc) {
        next + delta.to_int64().reinterpret_as_uint64()
      } else {
        next
      }
      return Fixed
    }
    Ret(extra) if w == 64 => {
      if !self.pop(bus, @ir.PC, extra) {
        return Faulted
      }
      return Returned
    }
    Call(delta) if w == 64 => {
      if !self.push(bus, next) {
        return Faulted
      }
      v[@ir.PC] = next + delta.to_int64().reinterpret_as_uint64()
      return Fixed
    }
    Indirect(src, call) if w == 64 => {
      let target = self.source(bus, src, w, next)
      if self.stop is ReadFault(_) {
        return Faulted
      }
      if call && !self.push(bus, next) {
        return Faulted
      }
      v[@ir.PC] = target
      return Indirect
    }
    Push(Reg(i)) if w == 64 => if !self.push(bus, v[i]) { return Faulted }
    Pop(Reg(i)) if w == 64 => if !self.pop(bus, i, 0) { return Faulted }
    Lea(Reg(i), a) if w >= 32 => v[i] = offset(v, a, next, true) & @ir.mask(w)
    Shuffle(Xmm(i), Xmm(j), lo, hi) => {
      guard dword_lanes(i, j, lo, hi) is Some((a, b, c, d)) else {
        return Graph
      }
      self.ensure_state(bus, @ir.VECTOR_STATE)
      shuffle_dwords(v, @ir.XMM + i * 2, a, b, c, d)
    }
    FloatMath(op, i, src, false) => {
      guard @ir.packed_arithmetic(op, w) is Some(action) else { return Graph }
      self.ensure_state(bus, @ir.VECTOR_STATE)
      let slot = match src {
        Xmm(j) => @ir.XMM + 2 * j
        Mem(a) => {
          let addr = offset(v, a, next, false)
          let read = self.wide_move(bus, addr, true, @ir.SLOTS, false)
          guard read is FallThrough else { return read }
          @ir.SLOTS
        }
        _ => return Graph
      }
      if !self.packed_math(bus, v[@ir.PC], action, @ir.XMM + 2 * i, slot) {
        return Faulted
      }
    }
    FloatMath(op, i, src, true) => {
      guard @ir.scalar_arithmetic(op, w) is Some(desc) else { return Graph }
      self.ensure_state(bus, @ir.VECTOR_STATE)
      let mask = @ir.mask(w)
      let dest = @ir.XMM + i * 2
      let b = match src {
        Xmm(j) => v[@ir.XMM + j * 2] & mask
        Mem(a) => {
          let n = self.word(bus, offset(v, a, next, false), w / 8)
          if self.stop is ReadFault(_) {
            return Faulted
          }
          n
        }
        _ => return Graph
      }
      let a = if op is FSqrt { b } else { v[dest] & mask }
      if !self.scalar_math(v[@ir.PC], desc, dest, mask, a, b) {
        return Faulted
      }
    }
    ScalarMove(Xmm(i), Xmm(j), clear) => {
      self.ensure_state(bus, @ir.VECTOR_STATE)
      let slot = @ir.XMM + i * 2
      let mask = @ir.mask(w)
      let low = v[@ir.XMM + j * 2] & mask
      if clear {
        v[slot] = low
        v[slot + 1] = 0UL
      } else {
        v[slot] = (v[slot] & mask.lnot()) | low
      }
    }
    Move(Xmm(i), Reg(j)) => {
      self.ensure_state(bus, @ir.VECTOR_STATE)
      v[@ir.XMM + i * 2] = v[j] & @ir.mask(w)
      v[@ir.XMM + i * 2 + 1] = 0UL
    }
    Move(Xmm(i), Mem(a)) | ScalarMove(Xmm(i), Mem(a), _) => {
      self.ensure_state(bus, @ir.VECTOR_STATE)
      let n = self.word(bus, offset(v, a, next, false), w / 8)
      if self.stop is ReadFault(_) {
        return Faulted
      }
      v[@ir.XMM + i * 2] = n
      v[@ir.XMM + i * 2 + 1] = 0UL
    }
    Move(Mem(a), Xmm(i)) | ScalarMove(Mem(a), Xmm(i), _) => {
      self.ensure_state(bus, @ir.VECTOR_STATE)
      if !self.put_word(
          bus,
          offset(v, a, next, false),
          w / 8,
          v[@ir.XMM + i * 2] & @ir.mask(w),
        ) {
        return Faulted
      }
    }
    PackedOp(Xor, i, Xmm(j)) if i == j => {
      self.ensure_state(bus, @ir.VECTOR_STATE)
      v[@ir.XMM + i * 2] = 0UL
      v[@ir.XMM + i * 2 + 1] = 0UL
    }
    VectorMove(Xmm(i), Xmm(j), _) => {
      self.ensure_state(bus, @ir.VECTOR_STATE)
      v[@ir.XMM + i * 2] = v[@ir.XMM + j * 2]
      v[@ir.XMM + i * 2 + 1] = v[@ir.XMM + j * 2 + 1]
    }
    VectorMove(Xmm(i), Mem(a), aligned) | VectorMove(Mem(a), Xmm(i), aligned) => {
      self.ensure_state(bus, @ir.VECTOR_STATE)
      let store = ins.op is VectorMove(Mem(_), _, _)
      let result = self.wide_move(
        bus,
        offset(v, a, next, false),
        aligned,
        @ir.XMM + i * 2,
        store,
      )
      if !(result is FallThrough) {
        return result
      }
    }
    Extend(Reg(i), src, bits, signed) => {
      let n = self.source(bus, src, bits, next)
      if self.stop is ReadFault(_) {
        return Faulted
      }
      let sign = 1UL << (bits - 1)
      write_gpr(v, i, w, if signed { (n ^ sign) - sign } else { n })
    }
    Move(Reg(i), src) => {
      let n = match src {
        Reg(j) => v[j]
        Xmm(j) => {
          self.ensure_state(bus, @ir.VECTOR_STATE)
          v[@ir.XMM + j * 2]
        }
        High(j) => v[j] >> 8
        Imm(n) => n
        Mem(a) => {
          let n = self.word(bus, offset(v, a, next, false), w / 8)
          if self.stop is ReadFault(_) {
            return Faulted
          }
          n
        }
        _ => return Graph
      }
      write_gpr(v, i, w, n)
    }
    Move(High(i), src) => {
      let n = self.source(bus, src, 8, next)
      if self.stop is ReadFault(_) {
        return Faulted
      }
      write_field(v, i, 8, true, n)
    }
    Exchange(Reg(i) | High(i) as a, Reg(j) | High(j) as b) =>
      exchange_fields(v, i, a is High(_), j, b is High(_), w)
    MoveIf(cc, Reg(i), src) => {
      // CMOV reads its source even when it keeps the old low bits.
      let n = self.source(bus, src, w, next)
      if self.stop is ReadFault(_) {
        return Faulted
      }
      write_gpr(v, i, w, if taken(v, cc) { n } else { v[i] })
    }
    Move(Mem(a), src) => {
      let n = match src {
        Reg(j) => v[j]
        High(j) => v[j] >> 8
        Imm(n) => n
        _ => return Graph
      }
      if !self.put_word(bus, offset(v, a, next, false), w / 8, n & @ir.mask(w)) {
        return Faulted
      }
    }
    ExtendPair => write_gpr(v, 2, w, 0UL - ((v[0] >> (w - 1)) & 1UL))
    BitTest(kind, Reg(i), src) => {
      let index = match src {
        Reg(j) => v[j].to_int()
        Imm(n) => n.to_int()
        _ => return Graph
      }
      let bit = 1UL << (index & (w - 1))
      let old = v[i]
      v[@ir.CF] = ((old & bit) != 0UL).to_uint64()
      match kind {
        TestBit => ()
        SetBit => write_gpr(v, i, w, old | bit)
        ResetBit => write_gpr(v, i, w, old & bit.lnot())
        FlipBit => write_gpr(v, i, w, old ^ bit)
      }
    }
    SetIf(cc, Reg(i)) => write_gpr(v, i, 8, taken(v, cc).to_uint64())
    SetIf(cc, High(i)) => write_field(v, i, 8, true, taken(v, cc).to_uint64())
    Unary(op, Reg(i)) if op is (Inc | Dec | Neg | Not) => unary(v, op, i, w)
    Shift(kind, Reg(i), count, None) if kind is (Left | Right | Arithmetic) => {
      let raw = match count {
        Reg(j) => v[j]
        Imm(n) => n
        _ => return Graph
      }
      shift(v, kind, i, w, raw)
    }
    SignedProduct(Reg(i), left, right) => {
      let a = self.source(bus, left, w, next)
      if self.stop is ReadFault(_) {
        return Faulted
      }
      let b = self.source(bus, right, w, next)
      if self.stop is ReadFault(_) {
        return Faulted
      }
      signed_product(v, i, a, b, w)
    }
    Binary(op, Reg(i), src) if op is (Adc | Sbb) => {
      let rhs = self.source(bus, src, w, next)
      if self.stop is ReadFault(_) {
        return Faulted
      }
      carry_alu(v, op, i, rhs, w, AllFlags)
    }
    Binary(op, dst, src) if op is (And | Or | Xor | Add | Sub | Cmp | Test) => {
      let mask = @ir.mask(w)
      let a = match dst {
        Reg(i) => v[i] & mask
        _ if op is (Cmp | Test) => {
          let n = self.source(bus, dst, w, next)
          if self.stop is ReadFault(_) {
            return Faulted
          }
          n
        }
        _ => return Graph
      }
      let rhs = match src {
        Reg(j) => v[j]
        High(j) => v[j] >> 8
        Imm(n) => n
        Mem(addr) => {
          let n = self.word(bus, offset(v, addr, next, false), w / 8)
          if self.stop is ReadFault(_) {
            return Faulted
          }
          n
        }
        _ => return Graph
      }
      binary(v, op, if dst is Reg(i) { i } else { -1 }, w, a, rhs)
    }
    _ => return Graph
  }
  v[@ir.PC] = next
  FallThrough
}
