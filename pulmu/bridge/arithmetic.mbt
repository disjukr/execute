// SPDX-License-Identifier: MIT

///|
/// The result and condition codes belong to one instruction and one
/// compiler instance. No memory or host object crosses the call.
let fp_extra : Ref[UInt64] = Ref(0UL)

///|
#export_name("fp")
pub fn calculate(
  code : Int32,
  x : UInt64,
  xh : UInt64,
  y : UInt64,
  yh : UInt64,
  ctrl : UInt64,
) -> UInt64 {
  let (lo, hi) = @fp.apply(code, x, xh, y, yh, ctrl)
  fp_extra.val = hi
  lo
}

///|
#export_name("fpMeta")
pub fn fp_meta() -> UInt64 {
  fp_extra.val
}
