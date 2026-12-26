// SPDX-License-Identifier: MIT

///|
/// Local profile of a prepared block. Only layout and cost estimates
/// may depend on this data. It never defines an entry or a successor.
#derive(Eq, Debug)
pub(all) struct BlockWeight {
  visits : Int32
  size : Int32
  slow : Bool
  // Conditional taken count, or hits on the preferred indirect
  // target. An indirect target always requires an actual PC check.
  taken : Int32
  samples : Int32
}

///|
/// One page-relative record. Counts saturate independently so a long
/// loop cannot put carry bits in another field. Bit 63 is reserved.
pub fn BlockWeight::pack(self : BlockWeight, offset : Int32) -> UInt64 {
  (offset & 4095).to_uint64() |
  (self.visits.clamp(min=0, max=16383).to_uint64() << 12) |
  (self.size.clamp(min=0, max=255).to_uint64() << 26) |
  (self.slow.to_uint64() << 34) |
  (self.taken.clamp(min=0, max=16383).to_uint64() << 35) |
  (self.samples.clamp(min=0, max=16383).to_uint64() << 49)
}

///|
pub fn BlockWeight::unpack(word : UInt64) -> BlockWeight? {
  let visits = (word >> 12).to_int() & 16383
  let size = (word >> 26).to_int() & 255
  let taken = (word >> 35).to_int() & 16383
  let samples = (word >> 49).to_int()
  guard visits > 0 && size > 0 && taken <= samples && samples <= 16383 else {
    return None
  }
  Some({ visits, size, slow: (word & (1UL << 34)) != 0UL, taken, samples, })
}

///|
/// Page-relative x87 hints carry a 4-bit run length at bits 12..15.
/// They can change plan selection but cannot prove any run-time guard.
pub const X87_HINT : Int32 = 1 << 26

///|
pub const X87_WIDE : Int32 = 1 << 16

///|
pub const X87_REJECTED : Int32 = 1 << 17
