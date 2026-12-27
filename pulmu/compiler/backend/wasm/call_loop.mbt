// SPDX-License-Identifier: MIT

///|
/// Recognize only ESP plus a small signed constant, modulo 2^32. A
/// register move, alignment mask or scaled index ends this proof.
fn stack_delta(nodes : Array[@ir.Node], value : Int32) -> Int32? {
  let mut id = value
  let mut delta = 0
  while id >= @ir.SLOTS {
    match nodes[id - @ir.SLOTS] {
      Bin(And, a, b) if b >= @ir.SLOTS &&
        nodes[b - @ir.SLOTS] is Literal(0xffffffffUL) => id = a
      Bin(Add, a, b) if b >= @ir.SLOTS && nodes[b - @ir.SLOTS] is Literal(d) => {
        delta += d.to_int()
        id = a
      }
      Bin(Sub, a, b) if b >= @ir.SLOTS && nodes[b - @ir.SLOTS] is Literal(d) => {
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
/// Entry is exclusive to the loop head. Every nested PUSH, POP, CALL
/// and RET shifts the bounds relative to the current ESP. Require
/// exactly the original ESP at the backedge and a unique displacement
/// at every instruction, including each scalar restart of a group.
/// The existing private field check still verifies the entire span,
/// write permission, lease and page before deriving any host pointer.
fn Code::bind_stack(c : Code, blocks : Array[@cfg.Block]) -> Bool {
  let offsets : Map[UInt64, Int32] = Map([])
  let mut bias = 0
  let mut low = 0
  let mut high = 0
  let mut count = 0
  for block in blocks {
    for step in block.steps {
      guard !offsets.contains(step.pc) else { return false }
      offsets[step.pc] = bias
      for node in step.nodes {
        if node is Check(a, size, false, _) &&
          private_field(step.nodes, a) is Some((@ir.SP, d)) {
          low = low.min(bias + d)
          high = high.max(bias + d + size)
          count += 1
        }
      }
      for (slot, value) in step.writes {
        if slot == @ir.SP {
          guard stack_delta(step.nodes, value) is Some(delta) else {
            return false
          }
          bias += delta
          guard bias >= -512 && bias <= 512 else { return false }
        }
      }
    }
  }
  guard bias == 0 && count >= 3 && high - low <= 1024 else { return false }
  c.stack_fields = Some((offsets, low, high))
  true
}

///|
/// One public entry and one loop header. Side entries still belong to
/// the original baseline. A full trip needs a single budget check. A
/// short remainder resumes at the header with no effects from the trip.
fn Code::loop_entry(
  c : Code,
  blocks : Array[@cfg.Block],
  edges : Array[@ir.LoopEdge],
) -> (Map[UInt64, Int32], Bool, FixedArray[Int32]?, Bool) {
  let labels = Map([])
  c.value(@ir.PC)
  c.address(blocks[0].pc)
  c.raw(b"\x52\x04\x40")
  c.lit(1UL)
  c.set(STOP)
  c.raw(b"\x0c\x02\x0b")
  if c.stack_fields is Some((_, low, high)) {
    // The backedge restores the low word of ESP. Test the entire
    // activation once, including both return addresses. Zero is the
    // miss sentinel for a split, a missing lease or an invalid page.
    c.raw(b"\x02\x40")
    c.value(@ir.SP)
    if low != 0 {
      c.lit(low.to_int64().reinterpret_as_uint64())
      c.op(0x7c)
    }
    c.raw(b"\xa7\xad")
    c.set(MOVE_ADDRESS)
    c.indexed_span(high - low, FIELD_PTR)
    c.set(FIELD_PTR)
    c.op(0x0b)
  }
  c.raw(b"\x03\x40")
  c.get(FUEL)
  c.lit(edges[edges.length() - 1].retired.to_uint64())
  c.raw(b"\x54\x0d\x03")
  for index, block in blocks {
    labels[block.pc] = index
    c.raw(b"\x02\x40")
  }
  (labels, true, None, false)
}

///|
/// All architectural effects up to the edge, including the real
/// return-address load and stack adjustment, are already committed.
/// On a miss, leave with the computed PC. Do not dispatch to an
/// interior block with the specialized predecessor's facts.
fn Code::loop_edge(
  c : Code,
  edge : @ir.LoopEdge,
  pc : UInt64,
  depth : Int32,
  epoch_address : UInt64,
  again : Bool,
) -> Unit {
  let base = pc & 0xfffff000UL
  if !(edge.transfer is Direct) {
    c.value(@ir.PC)
    c.address(edge.expected)
    c.raw(b"\x52\x04\x40")
    c.check_transition(base, None, epoch_address, depth + 1)
    c.lit(1UL)
    c.set(STOP)
    c.with_index(0x0c, depth + 1)
    c.op(0x0b)
  }
  // The only edge that can exhaust a whole trip is its final call.
  if again {
    c.yield_if_spent(depth)
  }
  c.check_transition(base, Some(edge.expected), epoch_address, depth)
  if again {
    c.with_index(0x0c, depth - 2)
  }
}
