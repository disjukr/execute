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
  let c = parent.begin_transfer(segments | mask)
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
  Some(c.transfer_fallback())
}

///|
/// The guard sees the original frame and caller ABI, even when a
/// second entry of this module is linked with a nonzero label.
fn Code::begin_transfer(parent : Code, segments : Int32) -> Code {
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
  c.guard_segments(segments, fallback=true)
  c.sparse = Some(FixedArray::make(@ir.SLOTS, 1))
  c
}

///|
fn Code::transfer_fallback(c : Code) -> Code {
  c.sparse = None
  c.op(0x0b)
  c.get(FRAME)
  c.get(ORIGIN)
  c.get(EPOCH)
  c.get(PARAM)
  c.get(BUDGET)
  c
}

///|
/// An observed baseline can already contain a whole function on a
/// different page, including all its cold exits. No new labels or
/// code pages can be introduced here. Try at most one graph per job.
fn Code::baseline_transfer(
  parent : Code,
  blocks : Array[@cfg.Block],
  words : Array[Int32],
  order : Map[UInt64, Int32],
  origin : UInt64,
  segments : Int32,
  count : Bool,
) -> Code? {
  guard parent.low_index() &&
    parent.epoch_global &&
    parent.short_access &&
    parent.versioned &&
    parent.shared &&
    (segments & @optimize.CS_LIMIT_GUARD) != 0 else {
    return None
  }
  let pcs = Map([])
  for b in blocks {
    pcs[b.pc] = b
  }
  for caller in blocks {
    guard caller.pc - origin < 4096UL &&
      caller.steps.last() is Some(call) &&
      @cfg.call(call) &&
      @cfg.fixed_target(call) is Some(target) &&
      target - origin >= 4096UL &&
      pcs.get(target) is Some(start) &&
      start.steps.any(s => s.x87 is Some(_)) &&
      call.next - origin < 4096UL &&
      pcs.get(call.next) is Some(after) &&
      after.steps.last() is Some(last) &&
      @cfg.returns(last) else {
      continue
    }
    let body = blocks.filter(b => b.pc >> 12 == target >> 12)
    let visits = []
    guard @optimize.float_transfer(caller, body, after, visits=Some(visits))
      is Some(plan) else {
      return None
    }
    // A branch can converge on the same return along several arms.
    // Combine disjoint visits so each completed block is counted once.
    let arms = Map([])
    for (pc, mask, next) in visits {
      let prior = arms.get((pc, next)).unwrap_or(0UL)
      guard (prior & mask) == 0UL else { return None }
      arms[(pc, next)] = prior | mask
    }
    // Use the actual observation slots, including the padding word
    // reserved for return voting. A split or missing record declines
    // the shortcut instead of changing later promotion decisions.
    let slots = Map([])
    for i, word in words {
      if word != 0 && (word & (1 << 29)) == 0 {
        slots[word & 4095] = i
      }
    }
    let records = []
    for (pc, next), mask in arms {
      guard order.get(pc) is Some(key) &&
        slots.get(key) is Some(index) &&
        pcs.get(pc) is Some(block) else {
        return None
      }
      let ret = index + 1 < words.length() && words[index + 1] == 0
      records.push((mask, block, index, ret, next))
    }
    let c = parent.begin_transfer(segments)
    c.float_leaf(
      plan,
      caller.pc,
      false,
      None,
      check_epoch=true,
      on_commit=Some(fn(homes) {
        let mut previous = 0UL
        let all = (1UL << plan.counts.length()) - 1UL
        for (mask, block, index, ret, next) in records {
          let selected = if mask == all { 0UL } else { mask }
          c.leaf_group(homes, previous, selected)
          previous = selected
          c.observe_transfer(block, index, false, ret, actual=next)
        }
        c.leaf_group(homes, previous, 0UL)
        if count {
          c.trip_tick(words.length())
        }
      }),
    )
    return Some(c.transfer_fallback())
  }
  None
}
