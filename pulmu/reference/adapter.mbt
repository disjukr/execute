// SPDX-License-Identifier: MIT

///|
/// The reference tests use the original typed bank copies and locks.
/// The adapter never enters a JIT body or the generated execution loop.
let adapter : Ref[Bytes] = Ref(b"")

///|
#export_name("memoryAdapter")
pub fn memory_adapter(maximum : UInt64, versioned : Bool) -> Int32 {
  adapter.val = @wasm.reference_adapter(maximum, versioned~)
  adapter.val.length()
}

///|
#export_name("adapterByte")
pub fn adapter_byte(index : Int32) -> Byte {
  adapter.val[index]
}
