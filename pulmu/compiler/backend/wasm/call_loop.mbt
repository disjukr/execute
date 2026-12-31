// SPDX-License-Identifier: MIT

///|
/// Recognize ESP modulo 2^32 or a full RSP plus a small displacement. A
/// register move, alignment mask or scaled index ends this proof.
fn stack_delta(
  nodes : Array[@ir.Node],
  value : Int32,
  wide~ : Bool = false,
  address~ : Bool = false,
) -> Int32? {
  let mut id = value
  let mut delta = 0
  while id >= @ir.SLOTS {
    match nodes[id - @ir.SLOTS] {
      Bin(And, a, b) if !wide &&
        b >= @ir.SLOTS &&
        nodes[b - @ir.SLOTS] is Literal(0xffffffffUL) => id = a
      Bin(Add, a, b) if b >= @ir.SLOTS && nodes[b - @ir.SLOTS] is Literal(d) => {
        if wide && d > 512UL && d < 0xfffffffffffffe00UL {
          return None
        }
        delta += d.to_int()
        id = a
      }
      // A decoded memory displacement precedes its base, while the
      // lifter puts the SP change from PUSH or RET on the right.
      Bin(Add, a, b) if address &&
        a >= @ir.SLOTS &&
        nodes[a - @ir.SLOTS] is Literal(d) => {
        if wide && d > 512UL && d < 0xfffffffffffffe00UL {
          return None
        }
        delta += d.to_int()
        id = b
      }
      Bin(Sub, a, b) if b >= @ir.SLOTS && nodes[b - @ir.SLOTS] is Literal(d) => {
        if wide && d > 512UL && d < 0xfffffffffffffe00UL {
          return None
        }
        delta -= d.to_int()
        id = a
      }
      _ => return None
    }
  }
  if id == @ir.SP && delta >= -512 && delta <= 512 {
    Some(delta)
  } else {
    None
  }
}

///|
/// One entry anchors each projection. Every nested PUSH, POP, CALL
/// and RET shifts the bounds relative to the current ESP. Require
/// exactly the original ESP at the backedge and a unique displacement
/// at every instruction, including each scalar restart of a group.
/// The existing private field check still verifies the entire span,
/// write permission, lease and page before deriving any host pointer.
fn stack_layout(
  blocks : Array[@cfg.Block],
  x87_only~ : Bool = false,
  wide~ : Bool = false,
) -> (Map[UInt64, Int32], Int32, Int32)? {
  let offsets : Map[UInt64, Int32] = Map([])
  let by_pc = Map([])
  for b in blocks {
    by_pc[b.pc] = b
  }
  let initial = Map([])
  initial[blocks[0].pc] = 0
  let pending = [blocks[0]]
  let mut low = 0
  let mut high = 0
  let mut count = 0
  // Every predecessor must agree at a join, including each possible
  // return to the latch and each call into the same nested function.
  for i = 0; i < pending.length(); i = i + 1 {
    let block = pending[i]
    let mut bias = initial[block.pc]
    for step in block.steps {
      guard !offsets.contains(step.pc) else { return None }
      offsets[step.pc] = bias
      for node in step.nodes {
        if node is Check(a, size, false, _) &&
          (!x87_only || (step.x87 is Some(_) && size == 4)) &&
          stack_displacement(step.nodes, a, wide) is Some(d) {
          low = low.min(bias + d)
          high = high.max(bias + d + size)
          count += 1
        }
      }
      for (slot, value) in step.writes {
        if slot == @ir.SP {
          guard stack_delta(step.nodes, value, wide~) is Some(delta) else {
            return None
          }
          bias += delta
          guard bias >= -512 && bias <= 512 else { return None }
        }
      }
    }
    for dst in block.successors {
      guard by_pc.get(dst) is Some(next) else { continue }
      if initial.get(dst) is Some(value) {
        guard value == bias else { return None }
      } else {
        initial[dst] = bias
        pending.push(next)
      }
    }
  }
  guard pending.length() == blocks.length() && count >= 3 && high - low <= 1024 else {
    return None
  }
  Some((offsets, low, high))
}

///|
/// Locate a dword from its original masked address, even when the
/// consumer is emitted outside the scalar step.
fn Code::stack_word_offset(
  c : Code,
  step : @ir.Step,
  id : Int32,
  size~ : Int32 = 4,
) -> Int32? {
  guard c.stack_fields is Some((offsets, low, high)) &&
    offsets.get(step.pc) is Some(bias) &&
    stack_displacement(step.nodes, id, false) is Some(d) &&
    bias + d >= low &&
    bias + d + size <= high else {
    return None
  }
  Some(bias + d - low)
}

///|
/// Issue a proof for one exact dword projection. The first comparison
/// must replace flags before any other observable effect. The backend
/// still tests the lease and pointer at the preceding flag definition.
fn Code::stack_comparison(c : Code, step : @ir.Step) -> Int32? {
  guard !step.branches &&
    !step.barrier &&
    step.event is None &&
    step.stores.is_empty() &&
    step.writes.all(w => w.0 >= @ir.PC && w.0 <= @ir.OF) else {
    return None
  }
  for i, n in step.nodes {
    if n is Check(a, 4, false, false) &&
      c.stack_word_offset(step, a) is Some(_) &&
      i + 1 < step.nodes.length() &&
      step.nodes[i + 1] is Load(ptr, 0, 4) &&
      ptr == @ir.SLOTS + i {
      return Some(ptr)
    }
  }
  None
}

///|
/// The source indices stay stable for SSA, stack proofs and deopt.
/// Only the order of Wasm labels changes. A copied leaf can return
/// directly to its own continuation after testing the real guest PC.
priv struct LoopOrder {
  sources : Array[Int32]
  labels : Map[UInt64, Int32]
  sites : Map[Int32, UInt64]
}

///|
/// Remove the outer backedge and try to lay out a DAG. Collapse small
/// shared RET blocks into the direct calls that reach them. An extra
/// entry, a large leaf or a second cycle keeps the indexed layout.
fn forward_loop(blocks : Array[@cfg.Block], spine : Int32) -> LoopOrder? {
  guard spine < blocks.length() else { return None }
  let labels = Map([])
  let leaves = Map([])
  for i, block in blocks {
    labels[block.pc] = i
    if i >= spine &&
      block.successors.length() > 1 &&
      @cfg.returns(block.steps[block.steps.length() - 1]) {
      guard block.steps.length() <= 8 && !block.steps.any(s => s.x87 is Some(_)) else {
        return None
      }
      leaves[block.pc] = i
    }
  }
  let nested = Map([])
  let incoming = FixedArray::make(blocks.length(), 0)
  let targets : FixedArray[Array[Int32]] = FixedArray::makei(blocks.length(), _ => {
    []
  })
  let mut copies = 0
  for i, block in blocks {
    if leaves.contains(block.pc) {
      incoming[i] = -1
      continue
    }
    for target in block.successors {
      let dst = if leaves.get(target) is Some(k) {
        let last = block.steps[block.steps.length() - 1]
        guard i >= spine &&
          block.successors.length() == 1 &&
          @cfg.call(last) &&
          @cfg.fixed_target(last) == Some(target) &&
          blocks[k].successors.contains(last.next) &&
          !leaves.contains(last.next) &&
          labels.contains(last.next) else {
          return None
        }
        copies += blocks[k].steps.length()
        guard copies <= 48 else { return None }
        nested[i] = (k, last.next)
        last.next
      } else {
        target
      }
      if labels.get(dst) is Some(j) {
        if j == 0 {
          // A graph without a prepaid spine can branch to its
          // public header from any budget-checked block.
          guard spine == 0 || i == spine - 1 else { return None }
        } else {
          targets[i].push(j)
          incoming[j] += 1
        }
      }
    }
  }
  let order : LoopOrder = { sources: [], labels: Map([]), sites: Map([]), }
  // Prefer the original spine at every choice. In particular its
  // straight edges stay adjacent until the short and long arms meet.
  for _ in 0..<(blocks.length() - leaves.length()) {
    let mut i = 0
    while i < blocks.length() && incoming[i] != 0 {
      i += 1
    }
    guard i < blocks.length() else { return None }
    incoming[i] = -1
    order.labels[blocks[i].pc] = order.sources.length()
    order.sources.push(i)
    if nested.get(i) is Some((leaf, site)) {
      order.sites[order.sources.length()] = site
      order.sources.push(leaf)
    }
    for j in targets[i] {
      incoming[j] -= 1
    }
  }
  Some(order)
}

///|
/// Validate metadata only. Both an entire single-entry loop and one
/// ordinary basic block can project the stack from their own entry.
fn Code::open_stack(
  c : Code,
  layout : (Map[UInt64, Int32], Int32, Int32)?,
  revisit : Bool,
) -> Unit {
  if layout is Some((_, low, high)) {
    // A side entry can reach the block with a different ESP. Reset
    // the sentinel before the first guard, even on a second visit.
    if revisit {
      c.lit(0UL)
      c.set(STACK_PTR)
    }
    c.raw(b"\x02\x40")
    c.value(@ir.SP)
    if low != 0 {
      c.lit(low.to_int64().reinterpret_as_uint64())
      c.op(0x7c)
    }
    c.raw(b"\xa7\xad")
    c.set(MOVE_ADDRESS)
    c.indexed_span(high - low, STACK_PTR)
    c.set(STACK_PTR)
    c.op(0x0b)
  }
}

///|
/// One public entry and one loop header. Side entries still belong to
/// the original baseline. The optional second arm shares the same
/// locals. Only verified edges can set its re-entry index.
fn Code::loop_entry(
  c : Code,
  blocks : Array[@cfg.Block],
  edges : Array[@ir.LoopEdge],
  order : LoopOrder?,
  cursor : @optimize.RegionRange?,
  rejoin : UInt64?,
  local_body : (@optimize.FloatLeaf, Bool, Bool)?,
) -> (Map[UInt64, Int32], Bool, FixedArray[Int32]?, Bool) {
  let labels = Map([])
  for index, block in blocks {
    labels[block.pc] = index
  }
  c.value(@ir.PC)
  c.address(blocks[0].pc)
  c.op(0x52)
  if rejoin is Some(pc) {
    // No public entry to this private label. Only a previous
    // completed trip can have spent fuel in the preface.
    c.get(BUDGET)
    c.get(FUEL)
    c.op(0x51)
    c.value(@ir.PC)
    c.address(pc)
    c.raw(b"\x52\x72\x71")
  }
  c.raw(b"\x04\x40")
  c.lit(1UL)
  c.set(STOP)
  c.raw(b"\x0c\x02\x0b")
  match local_body {
    Some((plan, count, false)) =>
      c.float_leaf(plan, blocks[0].pc, count, rejoin, exit_depth=1)
    Some(_) => ()
    None => c.open_stack(c.stack_fields, false)
  }
  if cursor is Some(plan) {
    c.open_range(plan, edges[edges.length() - 1].retired)
  }
  if rejoin is Some(pc) && order is None && !(local_body is Some((_, _, true))) {
    c.lit(labels[pc].to_uint64())
    c.lit(0UL)
    c.value(@ir.PC)
    c.address(pc)
    c.raw(b"\x51\x1b")
    c.set(DISPATCH)
  }
  c.raw(b"\x03\x40")
  if local_body is Some((plan, count, true)) {
    // The precise path can warm a missing translation. Reconsider
    // the fast loop only after the real backedge reaches its head.
    c.float_leaf(plan, blocks[0].pc, count, rejoin, exit_depth=2)
    if rejoin is Some(pc) && order is None {
      c.value(@ir.PC)
      c.address(pc)
      c.raw(b"\x51\x04\x40")
      c.lit(labels[pc].to_uint64())
      c.set(DISPATCH)
      c.op(0x0b)
    }
  }
  let count = match order {
    Some(o) => o.sources.length()
    None => blocks.length()
  }
  for _ in 0..<count {
    c.raw(b"\x02\x40")
  }
  let straight = order is Some(_) || blocks.length() == edges.length()
  if !straight {
    c.resume_labels(blocks.length())
  } else if rejoin is Some(pc) && order is Some(o) {
    c.value(@ir.PC)
    c.address(pc)
    c.op(0x51)
    c.with_index(0x0d, o.labels[pc])
  } else if edges.length() == blocks.length() &&
    edges.last() is Some(last) &&
    !(last.transfer is Exit) &&
    labels.get(last.expected) is Some(start) &&
    start > 0 &&
    start + 1 < blocks.length() {
    // Only the verified backedge can reach this loop with spent fuel.
    // A one-block inner cycle instead uses its own ordinary local loop.
    c.get(FUEL)
    c.get(BUDGET)
    c.op(0x52)
    c.with_index(0x0d, start)
  }
  (labels, straight, None, false)
}

///|
/// When the trace starts inside a callee its first outer RET may
/// return to a different caller. Split a long open path there so
/// the caller does not increase the minimum budget for the callee.
/// Keep short tails under the original guard. Every path entering
/// the suffix must pass through the same checked RET.
fn caller_suffix(
  blocks : Array[@cfg.Block],
  edges : Array[@ir.LoopEdge],
  labels : Map[UInt64, Int32],
) -> Int32 {
  guard edges.length() == blocks.length() &&
    edges.last() is Some({ transfer: Exit, retired: total, .. }) else {
    return 0
  }
  let mut depth = 0
  let mut furthest = 0
  for i, edge in edges {
    let block = blocks[i]
    if edge.transfer is Conditional {
      for pc in block.successors {
        if labels.get(pc) is Some(dst) {
          furthest = furthest.max(dst)
        }
      }
    } else if edge.transfer is Return {
      if depth > 0 {
        depth -= 1
      } else if furthest <= i && total - edge.retired >= 6 {
        return i + 1
      }
    } else if @cfg.call(block.steps[block.steps.length() - 1]) {
      depth += 1
    }
  }
  0
}

///|
/// The primary cycle needs a single trip guard. A RET from the
/// second arm can reach the latch with a smaller residual budget.
/// Demand the remaining suffix there before its first instruction.
fn Code::loop_budget(
  c : Code,
  edges : Array[@ir.LoopEdge],
  blocks : Array[@cfg.Block],
  index : Int32,
  depth : Int32,
  suffix : Int32,
) -> Unit {
  let mut last = edges.length() - 1
  if suffix > 0 {
    if index == 0 {
      last = suffix - 1
    } else if index != suffix {
      return
    }
  } else if index != 0 {
    if edges.length() < blocks.length() {
      let call = blocks[last].steps
      guard blocks[index].pc == call[call.length() - 1].next else { return }
    } else {
      // Subsequent trips skip the prefix charged at the public entry.
      guard !(edges[last].transfer is Exit) &&
        edges[last].expected == blocks[index].pc else {
        return
      }
    }
  }
  let prefix = if index > 0 { edges[index - 1].retired } else { 0 }
  c.get(FUEL)
  c.lit((edges[last].retired - prefix).to_uint64())
  c.op(0x54)
  c.with_index(0x0d, depth + 1)
}

///|
/// All architectural effects up to the edge, including the real
/// return-address load and stack adjustment, are already committed.
/// On a miss, leave with the computed PC. Do not dispatch to an
/// interior block with the specialized predecessor's facts.
fn Code::loop_edge(
  c : Code,
  edge : @ir.LoopEdge,
  ordinal : Int32,
  pc : UInt64,
  depth : Int32,
  epoch_address : UInt64,
  again : Bool,
  indexed : Bool,
  branch~ : @optimize.BranchFlag? = None,
) -> Unit {
  let base = pc & 0xfffffffffffff000UL
  // A final conditional can leave the trace with exactly zero fuel.
  // In that case budget exhaustion wins over the side exit.
  if again {
    c.yield_if_spent(depth)
  }
  if edge.transfer is Exit {
    c.check_transition(base, None, epoch_address, depth)
    c.lit(1UL)
    c.set(STOP)
    c.with_index(0x0c, depth)
    return
  }
  if !(edge.transfer is Direct) {
    c.compare_pc(edge.expected, branch, false)
    c.raw(b"\x04\x40")
    c.check_transition(base, None, epoch_address, depth + 1)
    c.lit(1UL)
    c.set(STOP)
    c.with_index(0x0c, depth + 1)
    c.op(0x0b)
  }
  if c.range_scans > 0 && c.epoch_global && edge.expected - base >= 4096UL {
    // A failed poll inside the scan has already accepted every earlier
    // crossing. Rechecking those here could stop one block too early.
    c.get(RANGE_FAILED)
    c.raw(b"\x50\x04\x40")
    c.check_transition(base, Some(edge.expected), epoch_address, depth + 1)
    c.op(0x05)
    c.get(RANGE_FAILED)
    c.lit(ordinal.to_uint64())
    c.raw(b"\x51\x04\x40")
    c.lit(9UL)
    c.set(STOP)
    c.with_index(0x0c, depth + 2)
    c.raw(b"\x0b\x0b")
  } else {
    c.check_transition(base, Some(edge.expected), epoch_address, depth)
  }
  if again {
    if indexed {
      c.lit(0UL)
      c.set(DISPATCH)
    }
    c.with_index(0x0c, depth - 2)
  }
}
