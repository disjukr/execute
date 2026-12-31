// SPDX-License-Identifier: MIT

///|
/// The first requested PC is the only callee. Each other PC is
/// the beginning of a caller block, not necessarily the CALL itself.
/// Derive the return address from the original instruction and decode
/// its continuation independently of any observed destination.
pub fn call_members(
  entries : Array[UInt64],
  pages : Map[UInt64, @ir.Image],
  chain~ : Bool = false,
  indirect~ : Bool = false,
) -> Array[@cfg.Block]? {
  guard entries.length() >= (if chain { 3 } else { 2 }) && entries.length() <= 5 else {
    return None
  }
  // A single predicted destination is a separate experiment. The
  // CALL must still decode to a dynamic PC and store its real return.
  guard !indirect || (!chain && entries.length() == 2) else { return None }
  let labels = Map([])
  for pc in entries {
    guard !labels.contains(pc) else { return None }
    labels[pc] = true
  }
  let members = []
  let mut remaining = 192
  for i = 1; i < entries.length(); i = i + 1 {
    // In a chain only the middle block calls the leaf. Decode
    // every outer target before committing to a bounded call graph.
    let target = entries[if chain && i > 1 { 1 } else { 0 }]
    guard observed_block(pages, labels, entries[i], remaining.min(64), true)
      is Some(caller) &&
      caller.steps.last() is Some(call) &&
      @cfg.call(call) &&
      call.event is None &&
      @cfg.fixed_target(call) == (if indirect { None } else { Some(target) }) &&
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
    if chain && i == 1 {
      guard continuation.steps.last() is Some(ret) && @cfg.returns(ret) else {
        return None
      }
    }
    remaining -= continuation.steps.length()
    members.push(caller)
    members.push(continuation)
  }
  Some(members)
}

///|
/// The public PC may be the start of a multi-block Tier 1 dispatch.
/// Entries are [callee, dispatch root, actual calling block, other
/// observed boundaries...]. All labels stay in one caller page. These
/// are hints, including those after a RET. The emitter always follows
/// the committed PC and exits at a missing label.
pub fn call_prefix(
  entries : Array[UInt64],
  pages : Map[UInt64, @ir.Image],
  roots~ : Int32 = 1,
) -> (Array[@cfg.Block], Array[@cfg.Block])? {
  // With multiple observed dispatch roots the calling block is the
  // second eligible entry. Other boundaries are only internal labels.
  guard entries.length() >= 3 &&
    entries.length() <= 34 &&
    roots >= 1 &&
    roots <= 4 &&
    roots < entries.length() else {
    return None
  }
  let target = entries[0]
  let root = entries[1]
  let caller = entries[2]
  let page = root >> 12
  guard target >> 12 != page &&
    call_members([target, caller], pages) is Some(sites) else {
    return None
  }
  let labels = Map([(sites[1].pc, true)])
  for i = 1; i < entries.length(); i = i + 1 {
    let pc = entries[i]
    guard pc >> 12 == page && !labels.contains(pc) else { return None }
    labels[pc] = true
  }
  let prefix = []
  let mut left = 192 - sites[0].steps.length() - sites[1].steps.length()
  for i = 1; i < entries.length(); i = i + 1 {
    if i == 2 {
      continue
    }
    guard left > 0 &&
      observed_block(pages, labels, entries[i], left.min(64), i <= roots)
      is Some(block) else {
      return None
    }
    left -= block.steps.length()
    prefix.push(block)
  }
  // The selected CALL is terminal for this Wasm invocation. Other
  // guest calls in the prefix are ordinary bounded region edges.
  prefix.push({ ..sites[0], root: roots > 1, })
  Some((sites, prefix))
}
