// SPDX-License-Identifier: MIT

///|
/// Build-time only. Keep the current component alive until the driver
/// copies it out. No generator enters a guest CPU or a compiler worker.
let component : Ref[Bytes] = Ref(b"")

///|
#borrow(bytes)
extern "wasm" fn pointer(bytes : Bytes) -> Int32 =
  #| (func (param i32) (result i32) (local.get 0))

///|
#export_name("output")
pub fn output() -> Int32 {
  pointer(component.val)
}

///|
#export_name("adapter")
pub fn adapter(maximum : UInt64) -> Int32 {
  component.val = @wasm.engine_adapter(maximum)
  component.val.length()
}

///|
#export_name("tier0")
pub fn tier0(maximum : UInt64) -> Int32 {
  component.val = @wasm.engine_tier0(maximum)
  component.val.length()
}
