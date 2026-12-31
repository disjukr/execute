// SPDX-License-Identifier: MIT

///|
/// A budget fitting one publication can run as a single transaction.
/// Keep the common short returns in their own function, so the precise
/// labels and the long arms need no live locals on this path. A miss
/// tail-calls the full entry with the original frame and budget.
fn Code::short_entry(
  parent : Code,
  source : @optimize.FloatLeaf,
  entry : UInt64,
  segments : Int32,
) -> Code? {
  guard parent.paged &&
    parent.low_index() &&
    parent.epoch_global &&
    !parent.probe_calls.is_empty() &&
    source.defer_flags &&
    @optimize.leaf_recovery(source) is Some((recipe, live)) else {
    return None
  }
  let base = { ..source, outputs: live, }
  guard base.short_cycle() is Some(plan) &&
    plan.window() is Some(w) &&
    // Keep the extra short entry for stack recurrences. A caller
    // with only invariant stack reads can use the regular batch.
    !w.carry.is_empty() &&
    w.can_batch(plan, entry) else {
    return None
  }
  let mask = plan.span_masks[0]
  let moving = mask & w.fixed.lnot()
  let plan = { ..plan, pinned_spans: mask, }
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
  c.arm_steps = parent.arm_steps
  let n = plan.spans.length()
  let first = (@ir.SLOTS + n + 2 + (n + 2) / 2).max(FP_TEMP + 1)
  let output = c.slot(first + plan.nodes.length())
  let active = output + 2 + plan.outputs.length()
  let ranges = active + 2
  let args = ranges + 3 * n
  let b = leaf_batch(args + 6, c.arm_steps.length())
  let homes : LeafHomes = {
    count: output,
    mask: output + 1,
    first: output + 2,
    active,
    batch: Some(b),
  }
  c.get(BASE)
  c.set(ORIGIN)
  c.get(DATA)
  c.set(EPOCH)
  c.get(SIZE)
  c.set(PARAM)
  c.raw(b"\x02\x40")
  c.get(BUDGET)
  c.tee(b.remaining)
  c.lit(@ir.PUBLISH_INTERVAL)
  c.raw(b"\x56\x0d\x00")
  c.guard_segments(segments)
  c.value(@ir.PC)
  c.address(entry)
  c.raw(b"\x52\x0d\x00")
  c.leaf_control()
  let snapshot = c.loop_snapshot(
    plan.spans,
    held=active + 1,
    roots=if plan.share_stamps { plan.pages } else { [] },
  )
  c.constants = Some(plan.nodes)
  c.aliases = Some(FixedArray::makei(plan.nodes.length(), i => first + i))
  let ready = FixedArray::make(plan.nodes.length(), false)
  c.leaf_window(plan, w, snapshot, ready)
  // Prove one interval per varying address and retain its host bias.
  // The page, its stripe and its disjointness stay fixed for this
  // transaction. Recompute only the start address on each trip.
  let probe = ready.copy()
  c.loop_spans(
    plan.spans,
    Some(snapshot),
    None,
    anchors=Some(plan.reads),
    definitions=Some((plan, probe)),
    opening=Some(moving),
    opened=w.fixed,
  )
  for i, span in plan.spans {
    if (moving & (1UL << i)) == 0UL {
      continue
    }
    c.span_address(plan.spans, span, None, Some((plan, probe)))
    let ptr = c.slot(@ir.SLOTS + i)
    let cache = ranges + 3 * i
    c.span_bounds(cache, ptr, span.high - span.low, (plan, probe))
    c.get(ptr)
    c.get(MOVE_ADDRESS)
    c.op(0x7d)
    c.set(cache + 2)
  }
  c.raw(b"\x03\x40")
  for i, span in plan.spans {
    if (moving & (1UL << i)) == 0UL {
      continue
    }
    let cache = ranges + 3 * i
    c.span_address(plan.spans, span, None, Some((plan, ready)))
    c.get(MOVE_ADDRESS)
    c.get(cache)
    c.op(0x7d)
    c.get(cache + 1)
    c.raw(b"\x56\x0d\x01")
    c.get(MOVE_ADDRESS)
    c.get(cache + 2)
    c.op(0x7c)
    c.set(c.slot(@ir.SLOTS + i))
  }
  c.leaf_guards(plan, plan.prefix.unwrap().guards, ready, 1)
  c.leaf_inputs(plan, ready, mask=Some(moving | 1UL), depth=1)
  for i, out in plan.outputs {
    if out.common {
      c.leaf_define(plan, out.values[0], ready)
      c.leaf_output(homes, i, out.values[0])
    }
  }
  c.leaf_choose(plan, plan.flow, homes, ready, 1, None, 0UL)
  for (id, i) in w.carry {
    c.get(homes.first + i)
    c.raw(b"\xa7\xad")
    c.set(c.slot(first + id - @ir.SLOTS))
  }
  for i, out in plan.outputs {
    if out.target is Register(r) && (r < @ir.CF || r > @ir.OF) {
      c.get(homes.first + i)
      c.set(VALUE + r)
    }
  }
  c.get(b.remaining)
  c.get(homes.count)
  c.op(0x7d)
  c.tee(b.remaining)
  c.raw(b"\x50\x45\x0d\x00\x0b")
  c.constants = None
  c.aliases = None
  c.raw(b"\x23\x00\xfe\x11\x03\x00")
  c.get(EPOCH)
  c.raw(b"\x52\x0d\x00")
  c.loop_claim(snapshot, false, None, deferred=Some((mask, active)))
  // No branch beyond this point can miss. Only stores present in at
  // least one of the executed arms are observable at the boundary.
  let mut open = 0UL
  for i, out in plan.outputs {
    if out.target is Word(span, d) {
      c.leaf_group(homes, open, out.arms)
      open = out.arms
      c.get(c.slot(@ir.SLOTS + span))
      c.get(homes.first + i)
      c.mem(0x3e, 0, d - plan.spans[span].low)
    }
  }
  c.leaf_group(homes, open, 0UL)
  c.loop_publish(snapshot)
  open = 0UL
  c.sparse = Some(FixedArray::make(@ir.SLOTS, 1))
  for i, out in plan.outputs {
    match out.target {
      Word(_, _) => ()
      Register(r) => {
        c.leaf_group(homes, open, 0UL)
        open = 0UL
        c.get(homes.first + i)
        if r >= @ir.CF && r <= @ir.OF {
          c.set(args + r - @ir.CF)
        } else {
          c.set(VALUE + r)
        }
      }
      Image(cell) => {
        c.leaf_group(homes, open, out.arms)
        open = out.arms
        c.fp_expand(VALUE + @ir.ST + 2 * cell, homes.first + i, false)
      }
    }
  }
  c.leaf_group(homes, open, 0UL)
  c.flag_values(recipe, args)
  c.sparse = None
  if !c.arm_steps.is_empty() {
    let base = c.imported_globals()
    c.with_index(0x23, base + 1)
    for i, _ in c.arm_steps {
      c.get(b.arms + i)
      c.op(0x7c)
    }
    c.with_index(0x24, base + 1)
    c.batch_tick(b, false)
    c.batch_tick(b, true)
  }
  for i in 0..<2 {
    c.get(FRAME)
    c.lit(0UL)
    c.mem(0x37, 3, (@ir.SLOTS + i) * 8)
  }
  c.get(BUDGET)
  c.raw(b"\x0f\x0b")
  c.get(FRAME)
  c.get(ORIGIN)
  c.get(EPOCH)
  c.get(PARAM)
  c.get(BUDGET)
  Some(c)
}
