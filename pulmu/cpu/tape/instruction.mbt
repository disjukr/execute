// SPDX-License-Identifier: MIT

///|
/// A CPU-local instruction stream contains triples of i64 words. The
/// first carries the opcode, two slot numbers, width, addressing mode,
/// detail and byte length. The next two are literal operands. The
/// stream never holds a host address, a frame or a reference to code.
pub const STEP = 0

///|
pub const NOP = 1

///|
pub const COPY = 2

///|
pub const SET = 3

///|
pub const GO = 4

///|
pub const LOAD = 5

///|
pub const STORE = 6

///|
pub const STORE_IMM = 7

///|
pub const ADDR = 8

///|
pub const PUSH = 9

///|
pub const POP = 10

///|
pub const CALL = 11

///|
pub const RETURN = 12

///|
pub const INDIRECT = 13

///|
pub const PUSH_IP = 14

///|
pub const INDIRECT_MEM = 15

///|
pub const CALL_MEM = 16

///|
pub const BRANCH = 17

///|
pub const DECODE = 18

///|
pub const COUNT = 19

///|
pub fn encode(
  op : Int32,
  length : Int32,
  a~ : Int32 = 0,
  b~ : Int32 = 0,
  width~ : Int32 = 0,
  mode~ : Int32 = 0,
  detail~ : Int32 = 0,
) -> UInt64 {
  op.to_uint64() |
  (a.to_uint64() << 8) |
  (b.to_uint64() << 16) |
  (width.to_uint64() << 24) |
  (mode.to_uint64() << 32) |
  (detail.to_uint64() << 44) |
  (length.to_uint64() << 60)
}
