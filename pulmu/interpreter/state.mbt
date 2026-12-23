// SPDX-License-Identifier: MIT

///|
#derive(Eq, @debug.Debug)
pub(all) enum Stop {
  Budget
  Outside
  Decode(@x86.DecodeError)
  Unaligned(UInt64)
  ReadFault(UInt64)
  WriteFault(UInt64)
}

///|
/// State lives outside the compiler. Guest addresses are independent of
/// the host's pointer size. data_base and data define a writable mapping.
pub struct Cpu {
  data : FixedArray[Byte]
  data_base : UInt64
  mut stop : Stop
  priv mut values : FixedArray[UInt64]
  priv pending : FixedArray[UInt64]
}

///|
pub fn Cpu::new(data_base : UInt64, size : Int32) -> Cpu {
  let values = FixedArray::make(@ir.SLOTS, 0UL)
  values[@ir.REST] = 0x202UL
  {
    data: FixedArray::make(size, 0),
    data_base,
    stop: Budget,
    values,
    pending: FixedArray::make(@ir.SLOTS, 0UL),
  }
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
