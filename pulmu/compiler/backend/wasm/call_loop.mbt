// SPDX-License-Identifier: MIT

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
