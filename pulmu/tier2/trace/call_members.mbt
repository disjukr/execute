// SPDX-License-Identifier: MIT

///|
/// The first requested PC is the only callee. Each other PC is
/// the beginning of a caller block, not necessarily the CALL itself.
/// Derive the return address from the original instruction and decode
/// its continuation independently of any observed destination.
pub fn call_members(
  entries : Array[UInt64],
  pages : Map[UInt64, @ir.Image],
) -> Array[@cfg.Block]? {
  guard entries.length() >= 2 && entries.length() <= 5 else { return None }
  let target = entries[0]
  let labels = Map([])
  for pc in entries {
    guard !labels.contains(pc) else { return None }
    labels[pc] = true
  }
  let members = []
  let mut remaining = 192
  for i = 1; i < entries.length(); i = i + 1 {
    guard observed_block(pages, labels, entries[i], remaining.min(64), true)
      is Some(caller) &&
      caller.steps.last() is Some(call) &&
      @cfg.call(call) &&
      @cfg.fixed_target(call) == Some(target) &&
      !labels.contains(call.next) else {
      return None
    }
    remaining -= caller.steps.length()
    labels[call.next] = true
    guard observed_block(pages, labels, call.next, remaining.min(64), true)
      is Some(continuation) &&
      continuation.steps.all(s => !@cfg.call(s)) else {
      return None
    }
    remaining -= continuation.steps.length()
    members.push(caller)
    members.push(continuation)
  }
  Some(members)
}
