// SPDX-License-Identifier: MIT

///|
priv enum Direct {
  Graph
  Faulted
  FallThrough
  Fixed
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
/// Common Win64 warmup instructions need no graph. Only accept forms
/// with one memory access, and commit registers after it succeeds.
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
      let addr = self.word(bus, v[@ir.SP], 8)
      if self.stop is ReadFault(_) {
        return Faulted
      }
      v[@ir.SP] += (8 + extra).to_uint64()
      v[@ir.PC] = addr
      return Returned
    }
    Call(delta) if w == 64 => {
      let sp = v[@ir.SP] - 8UL
      if !self.put_word(bus, sp, 8, next) {
        return Faulted
      }
      v[@ir.SP] = sp
      v[@ir.PC] = next + delta.to_int64().reinterpret_as_uint64()
      return Fixed
    }
    Push(Reg(i)) if w == 64 => {
      let sp = v[@ir.SP] - 8UL
      if !self.put_word(bus, sp, 8, v[i]) {
        return Faulted
      }
      v[@ir.SP] = sp
    }
    Pop(Reg(i)) if w == 64 => {
      let n = self.word(bus, v[@ir.SP], 8)
      if self.stop is ReadFault(_) {
        return Faulted
      }
      v[@ir.SP] += 8UL
      v[i] = n
    }
    Lea(Reg(i), a) if w >= 32 => v[i] = offset(v, a, next, true) & @ir.mask(w)
    Move(Reg(i), src) if w >= 32 => {
      let n = match src {
        Reg(j) => v[j]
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
      v[i] = n & @ir.mask(w)
    }
    Move(Mem(a), src) => {
      let n = match src {
        Reg(j) => v[j]
        Imm(n) => n
        _ => return Graph
      }
      if !self.put_word(bus, offset(v, a, next, false), w / 8, n & @ir.mask(w)) {
        return Faulted
      }
    }
    Binary(op, Reg(i), src) if w >= 32 &&
      op is (And | Or | Xor | Add | Sub | Cmp | Test) => {
      let mask = @ir.mask(w)
      let a = v[i] & mask
      let rhs = match src {
        Reg(j) => v[j]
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
      let b = rhs & mask
      let r = match op {
        And | Test => a & b
        Or => a | b
        Xor => a ^ b
        Add => (a + b) & mask
        _ => (a - b) & mask
      }
      if !(op is (Cmp | Test)) {
        v[i] = r
      }
      v[@ir.PF] = (((r & 255UL).popcnt() & 1) == 0).to_uint64()
      v[@ir.SF] = r >> (w - 1)
      v[@ir.ZF] = (r == 0UL).to_uint64()
      if op is (Cmp | Sub | Add) {
        let sub = !(op is Add)
        v[@ir.CF] = (if sub { a < b } else { r < a }).to_uint64()
        v[@ir.AF] = @ir.auxiliary(a, b, r)
        v[@ir.OF] = @ir.overflow(a, b, r, w - 1, sub)
      } else {
        v[@ir.CF] = 0UL
        v[@ir.AF] = 0UL
        v[@ir.OF] = 0UL
      }
    }
    _ => return Graph
  }
  v[@ir.PC] = next
  FallThrough
}
