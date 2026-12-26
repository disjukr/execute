// SPDX-License-Identifier: MIT

///|
/// One allocation per code window. The caller fills it before publication.
/// The bytes are immutable from the moment a page adopts the snapshot.
let input : Ref[Bytes] = Ref(b"")

///|
#export_name("reserveCode")
pub fn reserve_code(size : Int32) -> Int32 {
  input.val = Bytes::make(size, 0)
  @frame.snapshot_pointer(input.val)
}

///|
/// The inspection surface is stripped from the production engine.
#export_name("inspectDecode")
pub fn inspect_decode(offset : Int32, wide : Bool) -> Int32 {
  let ins = @decoder.decode(input.val, offset, wide) catch {
    Truncated => return -2
    TooLong => return -3
    Unsupported => return -4
    Invalid => return -5
  }
  ins.len | (ins.bits << 8) | (if ins.locked { 1 << 24 } else { 0 })
}

///|
#export_name("inspectOperand")
pub fn inspect_operand(offset : Int32, wide : Bool) -> UInt64 {
  let ins = @decoder.decode(input.val, offset, wide) catch { _ => return 0UL }
  let op : @x86.Operand = match ins.op {
    Move(_, src) => src
    Lea(_, address) => Mem(address)
    _ => return 0UL
  }
  match op {
    Imm(n) => n
    Mem(a) => {
      let segment = match a.segment {
        Flat => 0
        ES => 1
        CS => 2
        SS => 3
        DS => 4
        FS => 5
        GS => 6
      }
      (a.displacement.to_uint64() << 32) |
      ((a.base + 1) |
      ((a.index + 1) << 8) |
      (a.shift << 16) |
      (segment << 20) |
      (a.address_bits << 24)).to_uint64()
    }
    Reg(i) => i.to_uint64()
    High(i) => (i + 16).to_uint64()
    _ => 0UL
  }
}
