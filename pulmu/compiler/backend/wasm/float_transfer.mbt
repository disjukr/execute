// SPDX-License-Identifier: MIT

///|
/// An open spine can enter at a CALL block and end on its consumer.
/// Re-decode the complete callee on the subscribed image. The observed
/// RET and branch weights only nominate this graph.
fn open_transfer(
  blocks : Array[@cfg.Block],
  edges : Array[@ir.LoopEdge],
  pages : Map[UInt64, @ir.Image],
) -> (@optimize.FloatLeaf, Int32)? {
  let n = blocks.length()
  guard n >= 3 &&
    edges.length() == n &&
    edges[0].transfer is Direct &&
    edges[n - 1].transfer is Exit &&
    edges[n - 2].transfer is Return &&
    blocks[0].steps.last() is Some(call) &&
    @cfg.call(call) &&
    @cfg.fixed_target(call) is Some(target) &&
    blocks[1].pc == target &&
    blocks[n - 1].pc == call.next &&
    // The consumer can return to its own caller. That outer RET
    // publishes the actual popped PC. Only the inner RET is forwarded.
    blocks[n - 1].steps.last() is Some(last) &&
    !@cfg.call(last) &&
    @trace.called_function(pages, blocks) is Some(body) &&
    pages.get(target & 0xfffffffffffff000UL) is Some(page) else {
    return None
  }
  let (flat, mask, _) = @baseline.prepare_region(
    body,
    page,
    None,
    flat_data=true,
  )
  guard (mask & @optimize.CS_LIMIT_GUARD) != 0 &&
    @optimize.float_transfer(blocks[0], flat, blocks[n - 1]) is Some(plan) else {
    return None
  }
  Some((plan, mask))
}

///|
/// Try a complete direct call before the ordinary group wrapper.
/// Reading a fresh sparse frame is essential for independently callable
/// labels. A guard miss tail-calls the wrapper with its original ABI.
fn Code::transfer_entry(
  parent : Code,
  group : CallGroup,
  body : Array[@cfg.Block],
  segments : Int32,
  source : @ir.Image,
) -> Code? {
  guard !parent.probe_calls.is_empty() else { return None }
  // A shared prefix has exactly one CALL block. Only its second public
  // root can enter that block directly. Other roots (including a
  // single prefixed caller) must execute the prefix in the wrapper.
  let first = if group.prefix.is_empty() {
    0
  } else {
    guard group.aliases.length() >= 2 &&
      group.members.length() == 2 &&
      group.aliases[1] == group.members[0].pc else {
      return None
    }
    2
  }
  let (members, mask, _) = @baseline.prepare_region(
    group.members,
    source,
    None,
    flat_data=true,
  )
  let c = Code::new(
    compact=true,
    paged=true,
    leased=true,
    epoch_global=true,
    relocate=parent.relocate,
    short_access=parent.short_access,
    versioned=parent.versioned,
    shared=parent.shared,
  )
  c.get(BASE)
  c.set(ORIGIN)
  c.get(DATA)
  c.set(EPOCH)
  c.get(SIZE)
  c.set(PARAM)
  c.get(BUDGET)
  c.set(FUEL)
  c.typed = Some(TypedLocals::new(reals=true))
  c.raw(b"\x02\x40")
  c.guard_segments(segments | mask, fallback=true)
  c.sparse = Some(FixedArray::make(@ir.SLOTS, 1))
  let mut found = false
  for i = 0; i + 1 < members.length(); i = i + 2 {
    if @optimize.float_transfer(members[i], body, members[i + 1]) is Some(plan) {
      c.float_leaf(
        plan,
        members[i].pc,
        false,
        None,
        check_epoch=true,
        count_crossings=if group.count { Some(first + i) } else { None },
      )
      found = true
    }
  }
  guard found else { return None }
  c.sparse = None
  c.op(0x0b)
  c.get(FRAME)
  c.get(ORIGIN)
  c.get(EPOCH)
  c.get(PARAM)
  c.get(BUDGET)
  Some(c)
}
