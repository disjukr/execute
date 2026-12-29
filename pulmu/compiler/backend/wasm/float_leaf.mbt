// SPDX-License-Identifier: MIT

///|
/// Emit a definition on first demand along the current path. This
/// keeps untaken comparisons and products off the short return. A
/// child inherits only definitions that dominate its own entry.
fn Code::leaf_define(
  c : Code,
  plan : @optimize.FloatLeaf,
  id : Int32,
  ready : FixedArray[Bool],
) -> Unit {
  if id < @ir.SLOTS {
    return
  }
  let i = id - @ir.SLOTS
  if ready[i] {
    return
  }
  ready[i] = true
  let node = plan.nodes[i]
  if node is (Literal(_) | CodeAddress(_)) {
    return
  }
  node.each_input(dep => c.leaf_define(plan, dep, ready))
  match node {
    Load(_, _, bytes) => {
      let (span, d) = plan.reads[id]
      c.get(c.slot(@ir.SLOTS + span))
      c.mem(loop_load(bytes), 0, d - plan.spans[span].low)
    }
    FloatEval(_, a, _, _, _, _) => {
      // Exactness is checked before any arithmetic consumer runs.
      c.value(a)
      c.raw(b"\xbf\xb6")
      c.float_bits(32)
    }
    _ => c.node(node, 0, id)
  }
  c.set(c.slot(c.aliases.unwrap()[i]))
}

///|
/// Every input is zero or a normal binary32 of magnitude 2^-32
/// through 2^24. Include all sources, even a load whose eventual
/// result is dead. A denormal or signalling NaN can affect status.
fn Code::leaf_inputs(
  c : Code,
  plan : @optimize.FloatLeaf,
  ready : FixedArray[Bool],
) -> Unit {
  for raw, id in plan.reals {
    c.leaf_define(plan, id, ready)
    if raw != id {
      c.as_float(32, id)
      c.op(0xbb)
      c.as_float(64, raw)
      c.raw(b"\x62\x0d\x00")
    }
    c.value(id)
    c.lit(0x7fffffffUL)
    c.op(0x83)
    c.tee(TARGET)
    c.lit(0x2f800000UL)
    c.op(0x7d)
    c.lit(0x1c000000UL)
    c.op(0x56)
    c.get(TARGET)
    c.raw(b"\x50\x45\x71\x0d\x00")
  }
}

///|
/// The two locals following the graph hold the exact step count
/// and the subset of optional outputs produced along this path.
priv struct LeafHomes {
  count : Int32
  mask : Int32
  first : Int32
}

///|
fn Code::leaf_choose(
  c : Code,
  plan : @optimize.FloatLeaf,
  flow : @optimize.LeafFlow,
  homes : LeafHomes,
  ready : FixedArray[Bool],
  depth : Int32,
) -> Unit {
  match flow {
    Fork(flag, yes, no) => {
      c.leaf_define(plan, flag, ready)
      c.value(flag)
      c.raw(b"\x50\x45\x04\x40")
      c.leaf_choose(plan, yes, homes, ready.copy(), depth + 1)
      c.op(0x05)
      c.leaf_choose(plan, no, homes, ready, depth + 1)
      c.op(0x0b)
    }
    Return(arm) => {
      c.get(FUEL)
      c.lit(plan.counts[arm].to_uint64())
      c.tee(homes.count)
      c.op(0x54)
      c.with_index(0x0d, depth)
      let mut mask = 0UL
      for i, out in plan.outputs {
        let id = out.values[arm]
        if out.common || id < 0 {
          continue
        }
        mask = mask | out.bit
        c.leaf_define(plan, id, ready)
        c.value(id)
        c.set(homes.first + i)
      }
      c.lit(mask)
      c.set(homes.mask)
    }
  }
}

///|
fn Code::leaf_present(c : Code, homes : LeafHomes, bit : UInt64) -> Unit {
  if bit != 0UL {
    c.get(homes.mask)
    c.lit(bit)
    c.raw(b"\x83\x50\x45\x04\x40")
  }
}

///|
/// One successful transfer. All memory, control, numerical and
/// budget checks lead to the original entry before its first effect.
/// There are no further helper calls, traps or version checks once
/// the single stack writer has been acquired and all reads agree.
fn Code::float_leaf(
  c : Code,
  plan : @optimize.FloatLeaf,
  entry : UInt64,
  count : Bool,
) -> Unit {
  c.publish_word()
  c.raw(b"\x02\x40")
  // Alternate page labels keep their existing guards and resume PC.
  c.value(@ir.PC)
  c.address(entry)
  c.raw(b"\x52\x0d\x00")
  let mut shortest = plan.counts[0]
  for n in plan.counts {
    shortest = shortest.min(n)
  }
  c.get(FUEL)
  c.lit(shortest.to_uint64())
  c.raw(b"\x54\x0d\x00")
  // Masked exceptions, binary32 precision, nearest, sticky PE,
  // no pending exception summary, an empty x87 stack and entry TOP zero.
  c.value(@ir.FCW)
  c.lit(0xf3fUL)
  c.op(0x83)
  c.lit(0x3fUL)
  c.raw(b"\x52\x0d\x00")
  c.value(@ir.FSW)
  c.lit(0xb8a0UL)
  c.op(0x83)
  c.lit(0x20UL)
  c.raw(b"\x52\x0d\x00")
  c.value(@ir.FTW)
  c.lit(0xffffUL)
  c.raw(b"\x52\x0d\x00")
  let snapshot = c.loop_snapshot(plan.spans)
  c.loop_spans(plan.spans, Some(snapshot), None, anchors=Some(plan.reads))
  let n = plan.spans.length()
  let first = (@ir.SLOTS + n + 2 + (n + 2) / 2).max(FP_TEMP + 1)
  c.constants = Some(plan.nodes)
  c.aliases = Some(FixedArray::makei(plan.nodes.length(), i => first + i))
  let output = c.slot(first + plan.nodes.length())
  let homes : LeafHomes = {
    count: output,
    mask: output + 1,
    first: output + 2,
  }
  let ready = FixedArray::make(plan.nodes.length(), false)
  c.leaf_inputs(plan, ready)
  for i, out in plan.outputs {
    if out.common {
      let id = out.values[0]
      c.leaf_define(plan, id, ready)
      c.value(id)
      c.set(homes.first + i)
    }
  }
  c.leaf_choose(plan, plan.flow, homes, ready, 0)
  c.constants = None
  c.aliases = None
  c.loop_claim(snapshot, false, None)
  for i, out in plan.outputs {
    if out.target is Word(span, d) {
      c.leaf_present(homes, out.bit)
      c.get(c.slot(@ir.SLOTS + span))
      c.get(homes.first + i)
      c.mem(0x3e, 0, d - plan.spans[span].low)
      if out.bit != 0UL {
        c.op(0x0b)
      }
    }
  }
  c.loop_publish(snapshot)
  for i, out in plan.outputs {
    match out.target {
      Register(slot) => {
        c.get(homes.first + i)
        c.set(VALUE + slot)
      }
      Image(cell) => {
        c.leaf_present(homes, out.bit)
        c.fp_expand(VALUE + @ir.ST + 2 * cell, homes.first + i, false)
        if out.bit != 0UL {
          c.op(0x0b)
        }
      }
      Word(_, _) => ()
    }
  }

  if count {
    c.with_index(0x23, c.imported_globals())
    c.raw(b"\x42\x01\x7c")
    c.with_index(0x24, c.imported_globals())
  }
  // Do not materialize the cold arm's frame inputs or save unchanged
  // registers in its common epilogue. The return target is already in
  // PC. Budget exhaustion takes precedence over the external transfer.
  c.get(FRAME)
  c.get(BUDGET)
  c.get(homes.count)
  c.raw(b"\x52\xad")
  c.mem(0x37, 3, @ir.SLOTS * 8)
  c.get(FRAME)
  c.lit(0UL)
  c.mem(0x37, 3, (@ir.SLOTS + 1) * 8)
  c.get(homes.count)
  c.raw(b"\x0f\x0b")
}
