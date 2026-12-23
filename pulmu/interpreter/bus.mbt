// SPDX-License-Identifier: MIT

///|
/// Typed Wasm-to-Wasm calls keep the guest memory outside MoonBit's heap.
pub(all) struct Bus {
  mut frame : UInt64
  shared : Bool
  page : FuncRef[(UInt64, Int32) -> UInt64]
  load : FuncRef[(UInt64, Int32) -> UInt64]
  store : FuncRef[(UInt64, Int32, UInt64) -> UInt64]
  sync : FuncRef[(UInt64, Int32) -> UInt64]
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
fn Cpu::acquire(self : Cpu, bus : Bus, ptr : Int32) -> Unit {
  if bus.shared && !self.held {
    let base = (bus.load)(bus.frame + ((@ir.SLOTS + 2) * 8).to_uint64(), 8)
    let mask = (bus.load)(bus.frame + ((@ir.SLOTS + 3) * 8).to_uint64(), 8)
    let a = self.values[ptr]
    let b = self.second[ptr]
    let x = base + (((a >> 6) ^ (a >> 14)) & mask)
    let y = base + (((b >> 6) ^ (b >> 14)) & mask)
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
fn Cpu::bus_store(self : Cpu, bus : Bus, store : @ir.Store) -> Unit {
  let p = self.values[store.address]
  let value = self.values[store.value]
  let start = (p & 4095UL).to_int() + store.offset
  if start + store.bytes <= 4096 {
    ignore((bus.store)(p + store.offset.to_uint64(), store.bytes, value))
    return
  }
  let second = self.second[store.address]
  if start >= 4096 {
    ignore((bus.store)(second + (start - 4096).to_uint64(), store.bytes, value))
    return
  }
  for i in 0..<store.bytes {
    let at = if start + i < 4096 {
      p + (store.offset + i).to_uint64()
    } else {
      second + (start + i - 4096).to_uint64()
    }
    ignore((bus.store)(at, 1, value >> (8 * i)))
  }
}

///|
pub fn Cpu::restore(self : Cpu, bus : Bus) -> Unit {
  for i in 0..<@ir.SLOTS {
    self.values[i] = (bus.load)(bus.frame + (8 * i).to_uint64(), 8)
  }
}

///|
pub fn Cpu::save(self : Cpu, bus : Bus, reason : Int32, fault : UInt64) -> Unit {
  for i in 0..<@ir.SLOTS {
    ignore((bus.store)(bus.frame + (8 * i).to_uint64(), 8, self.values[i]))
  }
  ignore(
    (bus.store)(bus.frame + (@ir.SLOTS * 8).to_uint64(), 8, reason.to_uint64()),
  )
  ignore((bus.store)(bus.frame + ((@ir.SLOTS + 1) * 8).to_uint64(), 8, fault))
}
