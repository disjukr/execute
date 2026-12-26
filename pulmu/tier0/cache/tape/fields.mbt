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
pub fn base_reg(word : UInt64) -> Int32 {
  (word >> 32).to_int() & 4095
}

///|
pub fn detail(word : UInt64) -> Int32 {
  (word >> 44).to_int() & 65535
}
