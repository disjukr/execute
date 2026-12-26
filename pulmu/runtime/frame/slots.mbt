// SPDX-License-Identifier: MIT

///|
pub extern "wasm" fn can_lease() -> Bool = "frame" "canLease"

///|
pub extern "wasm" fn read_slot(frame : UInt64, slot : Int32) -> UInt64 = "frame" "readSlot"

///|
pub extern "wasm" fn write_slot(
  frame : UInt64,
  slot : Int32,
  value : UInt64,
) -> Unit = "frame" "writeSlot"

///|
/// Only immutable arrays, pinned by the active snapshot, are referenced
/// by prepared instructions. Frame and guest pointers are never cached.
#borrow(words)
pub extern "wasm" fn words_pointer(words : FixedArray[UInt64]) -> Int32 =
  #| (func (param i32) (result i32) (local.get 0))

///|
#borrow(bytes)
pub extern "wasm" fn snapshot_pointer(bytes : Bytes) -> Int32 =
  #| (func (param i32) (result i32) (local.get 0))
