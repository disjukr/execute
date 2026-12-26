// SPDX-License-Identifier: MIT

///|
/// Only immutable arrays, pinned by the active snapshot, are referenced
/// by prepared instructions. Frame and guest pointers are never cached.
#borrow(words)
extern "wasm" fn words_pointer(words : FixedArray[UInt64]) -> Int32 =
  #| (func (param i32) (result i32) (local.get 0))

///|
extern "wasm" fn form_count() -> Int32 = "handlers" "formCount"

///|
extern "wasm" fn copy_forms(destination : Int32) -> Unit = "handlers" "copyForms"

///|
extern "wasm" fn invoke_handler(
  frame : UInt64,
  operands : Int32,
  checks : Int32,
) -> UInt64 = "handlers" "executeHandler"

///|
/// Each checked operand has a first and last physical address.
/// The generated instruction returns before these slots can be reused.
let checks : FixedArray[UInt64] = FixedArray::make(@handler.MAX_CHECKS * 2, 0UL)

///|
let forms : Ref[FixedArray[UInt64]] = Ref([])

///|
const TERMINAL = 0x200000000UL

///|
/// Resolve the key once when decoding the instruction. The index is
/// stable for the lifetime of this build, independent of code placement.
fn bind_handler(
  ins : @x86.Instruction,
  pc : UInt64,
  wide : Bool,
) -> FixedArray[UInt64] {
  if forms.val.length() == 0 {
    forms.val = FixedArray::make(form_count(), 0UL)
    copy_forms(words_pointer(forms.val))
  }
  let keys = forms.val
  let record = FixedArray::make(@handler.WORDS, 0UL)
  let key = @handler.bind(record, ins, pc, wide)
  let mut lo = 0
  let mut hi = keys.length()
  while lo < hi {
    let mid = (lo + hi) >> 1
    let descriptor = keys[mid]
    let candidate = descriptor >> 1
    if candidate < key {
      lo = mid + 1
    } else if candidate > key {
      hi = mid
    } else {
      record[0] = mid.to_uint64() |
        (ins.locked.to_uint64() << 32) |
        ((descriptor & 1UL) << 33)
      return record
    }
  }
  abort("x86 decoder and handler catalog disagree")
}

///|
fn Snapshot::bind(
  self : Snapshot,
  pc : UInt64,
  ins : @x86.Instruction,
) -> FixedArray[UInt64] {
  let offset = (pc - self.base).to_int()
  if self.operands.get(offset) is Some(record) {
    return record
  }
  let record = bind_handler(ins, pc, self.wide)
  self.operands[offset] = record
  record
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
/// Prepared forms pass the bound address directly. A fused or scalar
/// fast path that cannot complete an access enters with zero before
/// making changes. Resolve that single instruction in the same image.
#export_name("executeDecoded")
pub fn execute_decoded(frame : UInt64, pc : UInt64, bound : Int32) -> UInt64 {
  let ptr = if bound != 0 {
    bound
  } else {
    let image = selected.val.unwrap().image.unwrap()
    let offset = (pc - image.base).to_int()
    let record = match image.operands.get(offset) {
      Some(record) => record
      None => {
        let ins = decode(image.code, offset, image.wide) catch {
          e => return decode_error(e).to_uint64() << 1
        }
        image.bind(pc, ins)
      }
    }
    words_pointer(record)
  }
  let result = invoke_handler(frame, ptr, words_pointer(checks))
  if plan.trace {
    direct[2] += result & 1UL
    counters[19] += 1UL
  }
  result
}

///|
#borrow(record)
fn inspect_handler(frame : UInt64, record : FixedArray[UInt64]) -> UInt64 {
  invoke_handler(frame, words_pointer(record), words_pointer(checks))
}

///|
/// Unit-test access to every generated body, including instructions
/// whose common case normally takes a specialized fast path.
#export_name("inspectInstruction")
pub fn inspect_instruction(frame : UInt64, pc : UInt64, wide : Bool) -> UInt64 {
  let ins = decode(input.val, 0, wide) catch {
    e => return decode_error(e).to_uint64() << 1
  }
  inspect_handler(frame, bind_handler(ins, pc, wide))
}
