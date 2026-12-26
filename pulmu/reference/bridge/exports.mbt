// SPDX-License-Identifier: MIT

///|
/// Test-only interpreter instance. Its register file, address space and
/// decode cache are independent of the generated execution module.
priv struct Session {
  mut code : FixedArray[Byte]
  mut image : @ir.Image
  mut cpu : @interpreter.Cpu
}

///|
let session : Session = {
  code: [],
  image: @ir.Image::new(b"", 0UL),
  cpu: @interpreter.Cpu::new(0UL, 0),
}

///|
#export_name("begin")
pub fn begin(size : Int32, data_base : UInt64, data_size : Int32) -> Unit {
  begin_code(size)
  session.cpu = @interpreter.Cpu::new(data_base, data_size)
}

///|
#export_name("beginCode")
pub fn begin_code(size : Int32) -> Unit {
  session.code = FixedArray::make(size, 0)
}

///|
#export_name("putWords")
pub fn put_words(
  index : Int32,
  a : UInt32,
  b : UInt32,
  c : UInt32,
  d : UInt32,
) -> Unit {
  let bytes = session.code
  guard index >= 0 && index <= bytes.length() - 16 else {
    abort("short compiler input")
  }
  bytes.unsafe_write_uint32_le(index, a)
  bytes.unsafe_write_uint32_le(index + 4, b)
  bytes.unsafe_write_uint32_le(index + 8, c)
  bytes.unsafe_write_uint32_le(index + 12, d)
}

///|
#export_name("putCode")
pub fn put_code(index : Int32, byte : Byte) -> Unit {
  session.code[index] = byte
}

///|
#export_name("seal")
pub fn seal(base : UInt64, long_mode : Bool) -> Unit {
  session.image = @ir.Image::new(
    Bytes::from_array(session.code[:]),
    base,
    long_mode~,
  )
  session.cpu.write(@ir.PC, base)
}

///|
/// Describe instructions in a recorded PC stream with the same decoder as
/// the reference interpreter. The low four bits are the instruction length.
/// This export belongs to the differential test bridge only.
#export_name("instructionInfo")
pub fn instruction_info(at : Int32) -> Int32 {
  let image = session.image
  guard at >= 0 && at < image.code.length() else { return 0 }
  let ins = @x86.decode(image.code, at, long_mode=image.long_mode) catch {
    _ => return 0
  }
  let kind = match ins.op {
    Jump(_) | FarJump(_) | FarImmediate(_, _) => 1
    JumpIf(_, _) | CountBranch(_, _) => 2
    Indirect(_, false) => 3
    Call(_) => 4
    Indirect(_, true) => 5
    Ret(_) | FarReturn(_, _) => 6
    System(_) => 7
    StringOp(Movs, _, _, _) => 8
    StringOp(_, _, _, _) => 9
    X87(_, _) => 10
    // Preserve the transfer width and register number to recognize
    // adjacent copies in the dynamic instruction stream.
    Move(Reg(dst), Mem(addr)) => {
      let kind = if dst == addr.base &&
        addr.index < 0 &&
        dst != 4 &&
        ins.bits == (if image.long_mode { 64 } else { 32 }) {
        15
      } else {
        11
      }
      kind | (dst << 4) | (ins.bits << 8)
    }
    Move(Mem(_), Reg(src)) => 12 | (src << 4) | (ins.bits << 8)
    VectorMove(Xmm(dst), Mem(_), _) => 13 | (dst << 4) | (ins.bits << 8)
    VectorMove(Mem(_), Xmm(src), _) => 14 | (src << 4) | (ins.bits << 8)
    _ => 0
  }
  (kind << 4) | ins.len
}

///|
#export_name("putData")
pub fn put_data(index : Int32, byte : Byte) -> Unit {
  session.cpu.data[index] = byte
}

///|
#export_name("getData")
pub fn get_data(index : Int32) -> Byte {
  session.cpu.data[index]
}

///|
#export_name("put")
pub fn put(index : Int32, value : UInt64) -> Unit {
  session.cpu.write(index, value)
}

///|
#export_name("get")
pub fn get(index : Int32) -> UInt64 {
  session.cpu.read(index)
}

///|
#export_name("setFlags")
pub fn set_flags(flags : UInt64) -> Unit {
  session.cpu.set_flags(flags)
}

///|
#export_name("flags")
pub fn flags() -> UInt64 {
  session.cpu.flags()
}

///|
#export_name("run")
pub fn run(budget : UInt64) -> UInt64 {
  session.cpu.run(session.image, budget)
}

///|
#export_name("stop")
pub fn stop() -> Int32 {
  reason(session.cpu.stop)
}

///|
fn reason(stop : @interpreter.Stop) -> Int32 {
  match stop {
    Promote => 22
    Budget => 0
    Outside => 1
    Decode(Truncated) => 2
    Decode(TooLong) => 3
    Decode(Unsupported) => 4
    Decode(Invalid) => 5
    Trap(reason, _) => reason
    Unaligned(_) => 6
    ReadFault(_) => 7
    WriteFault(_) => 8
    CodeChanged => 9
    System(event) => event.code()
  }
}

///|
#export_name("fault")
pub fn fault() -> UInt64 {
  fault_address(session.cpu.stop)
}

///|
fn fault_address(stop : @interpreter.Stop) -> UInt64 {
  match stop {
    Trap(_, addr) | Unaligned(addr) | ReadFault(addr) | WriteFault(addr) => addr
    _ => 0UL
  }
}
