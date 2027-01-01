// SPDX-License-Identifier: MIT

///|
pub fn kind(word : UInt64) -> Int32 {
  word.to_int() & 255
}

///|
pub fn dst(word : UInt64) -> Int32 {
  (word.to_int() >> 8) & 255
}

///|
pub fn bytes(word : UInt64) -> Int32 {
  (word >> 24).to_int() & 255
}

///|
/// The width byte on a bound handler is zero except on a prepared
/// PE32 REP. The low bits give the element size, bit 3 adds a source.
pub const REP_COPY = 8

///|
/// Segmented dword addressing occupies base codes that cannot name
/// a flat GPR. The lower three bits of BASE32 | reg select EAX..EDI.
pub const BASE32 = 24

///|
pub const NO_BASE32 = 17

///|
pub fn base_reg(word : UInt64) -> Int32 {
  (word >> 32).to_int() & 4095
}

///|
pub fn detail(word : UInt64) -> Int32 {
  (word >> 44).to_int() & 65535
}
