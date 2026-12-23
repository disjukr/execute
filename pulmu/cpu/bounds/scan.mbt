// SPDX-License-Identifier: MIT

///|
/// Number of complete elements we may advance while reserving a final
/// scalar iteration entirely inside the same 16-byte load.
pub fn scan_skip(
  width : Int32,
) -> Int32 where {
  proof_require: width == 1 || width == 2 || width == 4 || width == 8,
  proof_ensure: skip => skip > 0 && skip < 16 && skip * width + width == 16,
} {
  if width == 1 {
    15
  } else if width == 2 {
    7
  } else if width == 4 {
    3
  } else {
    1
  }
}
