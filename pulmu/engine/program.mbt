// SPDX-License-Identifier: MIT

///|
/// Address of the first unboxed i64. The caller retains ownership for
/// the entire duration of the generated code's access.
#borrow(words)
extern "wasm" fn words_pointer(words : FixedArray[UInt64]) -> Int32 =
  #| (func (param i32) (result i32) (local.get 0))

///|
/// The general stream and its temporary values are confined to a single
/// CPU instance. The frame argument always addresses process Memory64.
extern "wasm" fn micro_run(
  frame : UInt64,
  program : Int32,
  scratch : Int32,
) -> UInt64 = "micro" "microRun"

///|
let scratch : Ref[FixedArray[UInt64]] = Ref([])

///|
#borrow(program)
fn run_program(frame : UInt64, program : FixedArray[UInt64]) -> UInt64 {
  let words = (program.length() - 1) / @micro.WORDS * (@micro.STRIDE / 8)
  if scratch.val.length() < words {
    scratch.val = FixedArray::make(words * 2, 0UL)
  }
  micro_run(frame, words_pointer(program), words_pointer(scratch.val))
}

///|
fn decode_error(error : @x86.DecodeError) -> Int32 {
  match error {
    Truncated => 2
    TooLong => 3
    Unsupported => 4
    Invalid => 5
  }
}

///|
#export_name("inspectInstruction")
pub fn inspect_instruction(frame : UInt64, pc : UInt64, wide : Bool) -> UInt64 {
  let ins = decode(input.val, 0, wide) catch {
    e => return decode_error(e).to_uint64() << 1
  }
  run_program(frame, @micro.prepare(@ir.lift(ins, pc, long_mode=wide)))
}
