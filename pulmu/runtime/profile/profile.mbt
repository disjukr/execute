// SPDX-License-Identifier: MIT

///|
/// A synchronous compiler reads a private window in eight-byte words.
/// Nonnegative indices address the last OPEN response. FETCH checks
/// the candidate PC against the origin generation without copying code.
pub const OPEN = -1

///|
pub const FETCH = -2

///|
pub const CALLER = -3

///|
pub const SWEEP_CALLER = -4

///|
/// FETCH returns a signed visit count in the low 32 bits. Zero in
/// the entire word means there is no usable same-generation image.
pub const PRESENT : UInt64 = 1UL << 32

///|
pub const CANDIDATE : UInt64 = 1UL << 33

///|
pub const LEAF : UInt64 = 1UL << 34

///|
/// OPEN packs a 14-bit byte length, two attributes and 16-bit counts
/// of visits, branch pairs and x87 sites. A 4096-byte page has at most 4096
/// distinct starts and at most two observed destinations per start.
pub const WIDE : UInt64 = 1UL << 14

///|
pub const RETURNS : UInt64 = 1UL << 15

///|
pub fn header(
  length : Int32,
  wide : Bool,
  returns : Bool,
  visits : Int32,
  edges : Int32,
  x87~ : Int32 = 0,
) -> UInt64 {
  length.to_uint64() |
  (if wide { WIDE } else { 0UL }) |
  (if returns { RETURNS } else { 0UL }) |
  (visits.to_uint64() << 16) |
  (edges.to_uint64() << 32) |
  (x87.to_uint64() << 48)
}

///|
pub fn visit(offset : Int32, count : Int32) -> UInt64 {
  (offset.to_uint64() << 32) | count.reinterpret_as_uint().to_uint64()
}

///|
pub fn warmed_together(seen : Int32, heat : Int32) -> Bool {
  seen >= 2 && seen.to_int64() * 4L >= heat.to_int64()
}

///|
/// Single-page worker messages pack branch and sweep evidence in
/// page-relative words. They contain no live guest address or handle.
pub const INDIRECT_HINT : Int32 = 1 << 24

///|
pub const SWEEP_HINT : Int32 = 1 << 25
