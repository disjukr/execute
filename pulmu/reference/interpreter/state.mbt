// SPDX-License-Identifier: MIT

///|
#derive(Eq, @debug.Debug)
pub(all) enum Stop {
  Budget
  Outside
  Decode(@x86.DecodeError)
  Trap(Int32, UInt64)
  Unaligned(UInt64)
  ReadFault(UInt64)
  WriteFault(UInt64)
  CodeChanged
  Promote
  System(@x86.Event)
}

///|
/// State lives outside the compiler. Guest addresses are independent of
/// the host's pointer size. data_base and data define a writable mapping.
pub struct Cpu {
  data : FixedArray[Byte]
  data_base : UInt64
  priv pages : @mmu.Space?
  priv bus : Bus?
  priv mut second : FixedArray[UInt64]
  priv mut held : Bool
  priv mut low_lock : UInt64
  priv mut high_lock : UInt64
  mut stop : Stop
  priv mut values : FixedArray[UInt64]
  priv mut loaded : Int32
  priv mut changed : Int32
  priv pending : FixedArray[UInt64]
  priv scratch : @ir.StepBuffer?
  priv mut cache : @ir.DecodeCache?
}

///|
pub fn Cpu::new(
  data_base : UInt64,
  size : Int32,
  paged~ : Bool = false,
  bus~ : Bus? = None,
) -> Cpu {
  // The decoded path can stage one 128-bit memory operand after the frame.
  let capacity = if bus is Some(_) { @ir.SLOTS + 2 } else { @ir.SLOTS }
  let values = FixedArray::make(capacity, 0UL)
  values[@ir.REST] = 0x202UL
  values[@ir.MXCSR] = 0x1f80UL
  values[@ir.FCW] = 0x37fUL
  values[@ir.FTW] = 0xffffUL
  {
    data: FixedArray::make(size, 0),
    data_base,
    bus,
    second: if bus is Some(_) {
      FixedArray::make(capacity, 0UL)
    } else {
      []
    },
    held: false,
    low_lock: 0UL,
    high_lock: 0UL,
    pages: if paged {
      Some(@mmu.Space::new())
    } else {
      None
    },
    stop: Budget,
    values,
    loaded: @ir.ALL_STATE,
    changed: @ir.ALL_STATE,
    pending: FixedArray::make(@ir.SLOTS, 0UL),
    scratch: Some(@ir.StepBuffer::new()),
    cache: None,
  }
}

///|
/// Parked CPUs should not pin any instructions between wakeups.
pub fn Cpu::discard_decodes(self : Cpu) -> Unit {
  self.cache = None
}

///|
pub fn Cpu::read(self : Cpu, index : Int32) -> UInt64 {
  guard index >= 0 && index < @ir.SLOTS else { abort("invalid register") }
  self.values[index]
}

///|
pub fn Cpu::write(self : Cpu, index : Int32, value : UInt64) -> Unit {
  guard index >= 0 && index < @ir.SLOTS else { abort("invalid register") }
  self.values[index] = value
}

///|
let flag_positions : FixedArray[Int32] = [0, 2, 4, 6, 7, 11]

///|
pub fn Cpu::flags(self : Cpu) -> UInt64 {
  let mut result = self.values[@ir.REST]
  for i, bit in flag_positions {
    result = result | (self.values[@ir.CF + i] << bit)
  }
  result
}

///|
pub fn Cpu::set_flags(self : Cpu, flags : UInt64) -> Unit {
  self.values[@ir.REST] = flags & 0x8d5UL.lnot()
  for i, bit in flag_positions {
    self.values[@ir.CF + i] = (flags >> bit) & 1UL
  }
}

///|
pub fn Cpu::map(
  self : Cpu,
  address : UInt64,
  physical : UInt64,
  permissions : Int32,
) -> Bool {
  guard self.pages is Some(space) else { return false }
  if permissions != 0 &&
    (
      self.data.length() < 4096 ||
      physical > (self.data.length() - 4096).to_uint64()
    ) {
    return false
  }
  space.map(address, physical, permissions)
}

///|
fn Cpu::physical(self : Cpu, addr : UInt64) -> Int32 {
  if self.pages is Some(space) {
    (space.page(addr, 0) + (addr & 4095UL)).to_int()
  } else {
    addr.to_int()
  }
}
