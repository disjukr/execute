// SPDX-License-Identifier: MIT

///|
/// A return edge must compare the actual value popped by RET.
pub(all) enum LoopTransfer {
  Direct
  Conditional
  Return
  Exit
}

///|
/// A side exit reads the committed PC, registers and flags. The prefix
/// counts complete instructions since the header including the transfer.
pub(all) struct LoopEdge {
  transfer : LoopTransfer
  expected : UInt64
  retired : Int32
}
