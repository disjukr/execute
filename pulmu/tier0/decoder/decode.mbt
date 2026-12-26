// SPDX-License-Identifier: MIT

///|
/// One bounded cursor per CPU. The decoder sees only a private snapshot
/// and cannot call out to a host or inspect guest mappings.
priv struct Cursor {}

///|
extern "wasm" fn scan_begin(
  address : Int32,
  available : Int32,
  wide : Bool,
) -> Int32 = "decoder" "start"

///|
extern "wasm" fn scan_byte() -> Int32 = "decoder" "byte"

///|
extern "wasm" fn scan_position() -> Int32 = "decoder" "position"

///|
extern "wasm" fn scan_imm(size : Int32) -> UInt64 = "decoder" "immediate"

///|
extern "wasm" fn scan_address(
  m : Int32,
  bits : Int32,
  rex : Int32,
  wide : Bool,
) -> UInt64 = "decoder" "address"

///|
fn checked(n : Int32) -> Int32 raise @x86.DecodeError {
  match n {
    -2 => raise Truncated
    -3 => raise TooLong
    _ => n
  }
}

///|
impl @x86.Encoding for Cursor with fn octet(_) {
  checked(scan_byte())
}

///|
impl @x86.Encoding for Cursor with fn immediate(_, bits) {
  let v = scan_imm(bits >> 3)
  ignore(checked(scan_position()))
  v
}

///|
impl @x86.Encoding for Cursor with fn consumed(_) {
  scan_position()
}

///|
impl @x86.Encoding for Cursor with fn address(_, m, bits, rex, wide) {
  let addr = scan_address(m, bits, rex, wide)
  ignore(checked(scan_position()))
  let field = addr.to_int()
  (
    (field & 31) - 1,
    ((field >> 8) & 31) - 1,
    (field >> 16) & 3,
    (addr >> 32).to_int(),
  )
}

///|
#borrow(code)
pub fn decode(
  code : Bytes,
  offset : Int32,
  wide : Bool,
) -> @x86.Instruction raise @x86.DecodeError {
  guard offset >= 0 && offset < code.length() else { raise Truncated }
  let p = checked(
    scan_begin(
      @frame.snapshot_pointer(code) + offset,
      code.length() - offset,
      wide,
    ),
  )
  let segment : @x86.Segment = match p >> 26 {
    1 => ES
    2 => CS
    3 => SS
    4 => DS
    5 => FS
    6 => GS
    _ => Flat
  }
  @x86.match_opcode(
    Cursor::{ },
    p & 255,
    wide,
    (p & 512) != 0,
    (p & 256) != 0,
    (p >> 11) & 127,
    (p >> 18) & 255,
    (p & 1024) != 0,
    segment,
  )
}

///|
pub fn reason(error : @x86.DecodeError) -> Int32 {
  match error {
    Truncated => 2
    TooLong => 3
    Unsupported => 4
    Invalid => 5
  }
}
