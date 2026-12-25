// SPDX-License-Identifier: MIT

///|
#export_name("measureCompile")
pub fn measure_compile(mark : FuncRef[(Int32, Int32) -> Unit]) -> Unit {
  observe_compile.val = Some(fn(stage, count) { mark(stage, count) })
}
