// SPDX-License-Identifier: MIT

///|
/// Typed Wasm-to-Wasm calls keep the guest memory outside MoonBit's heap.
pub(all) struct Bus {
  mut frame : UInt64
  shared : Bool
  versioned : Bool
  copies : FixedArray[UInt64]?
  page : FuncRef[(UInt64, Int32) -> UInt64]
  load : FuncRef[(UInt64, Int32) -> UInt64]
  store : FuncRef[(UInt64, Int32, UInt64) -> UInt64]
  restore : FuncRef[(UInt64, FixedArray[UInt64], Int32) -> Unit]
  save : FuncRef[(UInt64, FixedArray[UInt64], Int32, UInt64, UInt64) -> Unit]
  sync : FuncRef[(UInt64, Int32) -> UInt64]
  mut access : FuncRef[
    (UInt64, UInt64, Int32, UInt64, FixedArray[UInt64]) -> UInt64,
  ]?
  mut transfer : FuncRef[
    (UInt64, UInt64, Int32, UInt64, FixedArray[UInt64]) -> UInt64,
  ]?
  mut packed : FuncRef[(Int32, Int32, Int32, FixedArray[UInt64]) -> Int32]?
  mut probe : FuncRef[(UInt64, UInt64) -> UInt64]?
  mut heat : FuncRef[(UInt64, Int32, Int32, Int32) -> Int32]?
}

///|
/// Trace-only totals. Count retired work including partial blocks, never
/// the nominal size of an interrupted replay. Shared accounting for
/// repeated memory spans and collapsed arithmetic iterations.
fn record_replay(
  counters : FixedArray[UInt64],
  count : Int32,
  run : Run,
  retired : UInt64,
  batched : UInt64,
  pc : UInt64,
  next : UInt64,
) -> Unit {
  counters[4] += retired
  if count == COMPILING {
    counters[5] += retired
  }
  counters[6] += batched
  if run.banks == @ir.ALL_STATE {
    counters[7] += retired
  } else if (run.banks & @ir.VECTOR_STATE) != 0 {
    counters[8] += retired
  } else if (run.banks & @ir.SYSTEM_STATE) != 0 {
    counters[12] += retired
  }
  counters[9] += 1UL
  if retired < run.size {
    counters[10] += 1UL
  }
  profile_run(counters, run, retired, pc, next)
}

///|
fn Cpu::release(self : Cpu) -> Unit {
  if self.held && self.bus is Some(bus) {
    if self.high_lock != 0UL {
      ignore((bus.sync)(self.high_lock, 2))
    }
    ignore((bus.sync)(self.low_lock, 2))
    self.held = false
  }
}

///|
fn stripe(base : UInt64, mask : UInt64, p : UInt64) -> UInt64 {
  base + (((p >> 6) ^ (p >> 14)) & mask)
}

///|
fn Cpu::acquire(self : Cpu, bus : Bus, ptr : Int32) -> Unit {
  if bus.shared && !self.held {
    let base = (bus.load)(bus.frame + ((@ir.SLOTS + 2) * 8).to_uint64(), 8)
    let mask = (bus.load)(bus.frame + ((@ir.SLOTS + 3) * 8).to_uint64(), 8)
    let a = self.values[ptr]
    let b = self.second[ptr]
    let x = stripe(base, mask, a)
    let y = stripe(base, mask, b)
    self.low_lock = @bounds.first_lock(x, y)
    self.high_lock = @bounds.next_lock(x, y, self.low_lock)
    ignore((bus.sync)(self.low_lock, 1))
    if self.high_lock != 0UL {
      ignore((bus.sync)(self.high_lock, 1))
    }
    self.held = true
  }
}

///|
/// Store the second host page against the check node, not the instruction.
/// The first byte in a different mapping must fault before any data moves.
fn Cpu::translate(
  self : Cpu,
  bus : Bus,
  id : Int32,
  addr : UInt64,
  bytes : Int32,
  write : Bool,
) -> UInt64 {
  let access = if write { @mmu.WRITE } else { @mmu.READ }
  let end = addr + (bytes - 1).to_uint64()
  let first = if end < addr { @mmu.MISS } else { (bus.page)(addr, access) }
  if first == @mmu.MISS {
    self.stop = if write { WriteFault(addr) } else { ReadFault(addr) }
    return @mmu.MISS
  }
  let offset = addr & 4095UL
  let mut changed = first & 1UL
  self.second[id] = first & @mmu.PAGE_MASK
  if offset + bytes.to_uint64() > 4096UL {
    let next = end & @mmu.PAGE_MASK
    let second = (bus.page)(next, access)
    if second == @mmu.MISS {
      self.stop = if write { WriteFault(next) } else { ReadFault(next) }
      return @mmu.MISS
    }
    self.second[id] = second & @mmu.PAGE_MASK
    changed = changed | (second & 1UL)
  }
  if write && changed != 0UL {
    self.stop = CodeChanged
  }
  (first & @mmu.PAGE_MASK) | offset
}

///|
fn Cpu::read_operand(
  self : Cpu,
  bus : Bus,
  ptr : Int32,
  offset : Int32,
  bytes : Int32,
  barrier : Bool,
) -> UInt64 {
  let p = self.values[ptr]
  if bus.versioned &&
    !barrier &&
    !self.held &&
    (p & 4095UL).to_int() + offset + bytes <= 4096 {
    let base = (bus.load)(bus.frame + ((@ir.SLOTS + 2) * 8).to_uint64(), 8)
    let mask = (bus.load)(bus.frame + ((@ir.SLOTS + 3) * 8).to_uint64(), 8)
    let word = stripe(base, mask, p)
    let before = (bus.sync)(word, 3)
    let value = (bus.load)(p + offset.to_uint64(), bytes)
    let after = (bus.sync)(word, 3)
    if @bounds.stable_generation(before, after) {
      return value
    }
  }
  self.acquire(bus, ptr)
  let value = self.bus_load(bus, ptr, offset, bytes)
  if !barrier {
    self.release()
  }
  value
}

///|
fn Cpu::bus_load(
  self : Cpu,
  bus : Bus,
  ptr : Int32,
  offset : Int32,
  bytes : Int32,
) -> UInt64 {
  let p = self.values[ptr]
  let start = (p & 4095UL).to_int() + offset
  if start + bytes <= 4096 {
    return (bus.load)(p + offset.to_uint64(), bytes)
  }
  let second = self.second[ptr]
  if start >= 4096 {
    return (bus.load)(second + (start - 4096).to_uint64(), bytes)
  }
  let mut n = 0UL
  for i in 0..<bytes {
    let at = if start + i < 4096 {
      p + (offset + i).to_uint64()
    } else {
      second + (start + i - 4096).to_uint64()
    }
    n = n | ((bus.load)(at, 1) << (8 * i))
  }
  n
}

///|
fn Cpu::bus_store(
  self : Cpu,
  bus : Bus,
  ptr : Int32,
  offset : Int32,
  bytes : Int32,
  value : UInt64,
) -> Unit {
  let p = self.values[ptr]
  let start = (p & 4095UL).to_int() + offset
  if start + bytes <= 4096 {
    ignore((bus.store)(p + offset.to_uint64(), bytes, value))
    return
  }
  let second = self.second[ptr]
  if start >= 4096 {
    ignore((bus.store)(second + (start - 4096).to_uint64(), bytes, value))
    return
  }
  for i in 0..<bytes {
    let at = if start + i < 4096 {
      p + (offset + i).to_uint64()
    } else {
      second + (start + i - 4096).to_uint64()
    }
    ignore((bus.store)(at, 1, value >> (8 * i)))
  }
}

///|
pub fn Cpu::restore(self : Cpu, bus : Bus) -> Unit {
  self.loaded = @ir.SCALAR_STATE
  self.changed = @ir.ALL_STATE
  (bus.restore)(bus.frame, self.values, @ir.SCALAR_STATE)
  if bus.copies is Some(c) {
    c[0] += 1UL
    c[2] += @ir.XMM.to_uint64()
  }
}

///|
/// A validated warm link knows the current PC. Pull any other banks
/// from the bound frame on demand before their first prepared use.
pub fn Cpu::resume_at(self : Cpu, bus : Bus, pc : UInt64, kept : Int32) -> Unit {
  self.values[@ir.PC] = pc
  self.loaded = @ir.PC_STATE | kept
  self.changed = @ir.PC_STATE
  if bus.copies is Some(c) {
    c[0] += 1UL
    c[39] += slots(kept)
  }
}

///|
/// A save publishes the dirty slots without invalidating the local copy.
#inline
pub fn Cpu::loaded_banks(self : Cpu) -> Int32 {
  self.loaded
}

///|
fn slots(banks : Int32) -> UInt64 {
  let mut n = 8 * (banks & (@ir.LOW_GPRS | @ir.HIGH_GPRS)).popcnt()
  n += ((banks & @ir.PC_STATE) != 0).to_int()
  n += (@ir.REST - @ir.CF) * ((banks & @ir.FLAG_STATE) != 0).to_int()
  n += (@ir.XMM - @ir.REST) * ((banks & @ir.EXTRA_STATE) != 0).to_int()
  n += (@ir.FCW - @ir.XMM) * ((banks & @ir.VECTOR_STATE) != 0).to_int()
  n += (@ir.SLOTS - @ir.FCW) * ((banks & @ir.SYSTEM_STATE) != 0).to_int()
  n.to_uint64()
}

///|
/// Fill only missing banks. Earlier blocks in this interpreter chain
/// may already have changed some of the values still in the GC array.
fn Cpu::ensure_state(self : Cpu, bus : Bus, required : Int32) -> Unit {
  let missing = required & self.loaded.lnot()
  if missing != 0 {
    (bus.restore)(bus.frame, self.values, missing)
    if bus.copies is Some(c) {
      c[2] += slots(missing)
    }
    self.loaded = self.loaded | missing
  }
}

///|
pub fn Cpu::save(self : Cpu, bus : Bus, reason : Int32, fault : UInt64) -> Unit {
  let dirty = self.loaded & self.changed
  (bus.save)(bus.frame, self.values, dirty, reason.to_uint64(), fault)
  if bus.copies is Some(c) {
    c[1] += 1UL
    c[3] += slots(dirty)
  }
}
