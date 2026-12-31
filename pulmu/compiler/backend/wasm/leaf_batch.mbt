// SPDX-License-Identifier: MIT

///|
/// Tentative trips advance only private locals. No frame, guest page,
/// flag recipe, x87 cell or fuel change is visible before validation.
priv struct LeafBatch {
  remaining : Int32
  floor : Int32
  arms : Int32
  shadow : Int32
  saved : Array[(Int32, Int32, Int32)]
}

///|
fn leaf_batch(start : Int32, n : Int32) -> LeafBatch {
  {
    remaining: start,
    floor: start + 1,
    arms: start + 2,
    shadow: start + 2 + n,
    saved: [],
  }
}

///|
/// Redirect the register inputs of the inner loop to shadow locals.
/// The outer definitions still dominate the rollback path. End the
/// redirection before emitting any frame transfers or flag recovery.
fn Code::batch_begin(
  c : Code,
  b : LeafBatch,
  plan : @optimize.FloatLeaf,
  homes : LeafHomes,
  shortest : Int32,
) -> Unit {
  c.raw(b"\x03\x40\x02\x40")
  c.get(FUEL)
  c.set(b.remaining)
  // Leave room for the longest next trip unless the entire
  // remaining budget already fits within one publication.
  let mut longest = shortest
  for cost in plan.counts {
    longest = longest.max(cost)
  }
  c.get(FUEL)
  c.lit(@ir.PUBLISH_INTERVAL - longest.to_uint64())
  c.op(0x7d)
  c.lit(shortest.to_uint64())
  c.get(FUEL)
  c.lit(@ir.PUBLISH_INTERVAL)
  c.op(0x56)
  c.with_index(0x23, c.epoch_global.to_int())
  c.raw(b"\x45\x71\x1b")
  c.set(b.floor)
  c.lit(0UL)
  c.set(homes.mask)
  c.lit(0UL)
  c.set(homes.active)
  // Only a page turn or a full window retries from the next head.
  // A real guard failure must take the ordinary path exactly once.
  c.lit(0UL)
  c.set(homes.active + 1)
  for i, _ in c.arm_steps {
    c.lit(0UL)
    c.set(b.arms + i)
  }
  for i, out in plan.outputs {
    if out.target is Register(r) {
      let slot = VALUE + r
      let old = c.local_index(slot)
      c.get(slot)
      c.set(b.shadow + r)
      let next = c.local_index(b.shadow + r)
      c.locals[slot] = next
      b.saved.push((r, i, old))
    }
  }
}

///|
/// Finish one speculative iteration. A guard on the next iteration
/// may still end the group, so its common outputs must not overwrite
/// the last successful ones. Optional outputs retain their last value.
fn Code::batch_next(
  c : Code,
  b : LeafBatch,
  w : @optimize.LeafWindow,
  plan : @optimize.FloatLeaf,
  homes : LeafHomes,
  first : Int32,
) -> Unit {
  for i, out in plan.outputs {
    if out.common && !w.frozen.contains(i) {
      c.leaf_output(homes, i, out.values[0])
    }
  }
  for (id, i) in w.carry {
    c.get(homes.first + i)
    c.raw(b"\xa7\xad")
    c.set(c.slot(first + id - @ir.SLOTS))
  }
  for (r, i, old) in b.saved {
    c.get(homes.first + i)
    c.set(b.shadow + r)
    c.locals[VALUE + r] = old
  }
  c.get(b.remaining)
  c.get(homes.count)
  c.op(0x7d)
  c.tee(b.remaining)
  c.get(b.floor)
  c.op(0x5a)
  if !c.arm_steps.is_empty() {
    c.raw(b"\x04\x40")
    c.trip_tick(1)
    c.raw(b"\x0c\x02\x0b")
  } else {
    c.raw(b"\x0d\x01")
  }
  c.lit(1UL)
  c.set(homes.active + 1)
  c.raw(b"\x0b\x0b")
  // A failing first iteration has no state to publish.
  c.get(FUEL)
  c.get(b.remaining)
  c.op(0x7d)
  c.tee(homes.count)
  c.raw(b"\x50\x0d\x00")
}

///|
fn Code::batch_tick(c : Code, b : LeafBatch, success : Bool) -> Unit {
  let base = c.imported_globals()
  let slot = base + (if success { 0 } else { 2 })
  c.with_index(0x23, slot)
  for i, _ in c.arm_steps {
    c.get(b.arms + i)
    c.op(0x7c)
    if success {
      c.with_index(0x23, base + 3 + i)
      c.get(b.arms + i)
      c.op(0x7c)
      c.with_index(0x24, base + 3 + i)
    }
  }
  c.with_index(0x24, slot)
}

///|
/// A read-only argument may be invariant but not needed until a late
/// return. Keep the interval tag as a valid bit. Only a complete set
/// of checked inputs for that span may be reused, with the original
/// generation still validated for every group that uses the span.
fn Code::leaf_late(
  c : Code,
  plan : @optimize.FloatLeaf,
  snapshot : LoopSnapshot,
  ready : FixedArray[Bool],
  late : UInt64,
  opened : UInt64,
  depth : Int32,
) -> Unit {
  for i, _ in plan.spans {
    let bit = 1UL << i
    if (late & bit) == 0UL {
      continue
    }
    let valid = snapshot.pages + 2 * i
    c.get(valid)
    c.raw(b"\x50\x04\x40")
    c.loop_spans(
      plan.spans,
      Some(snapshot),
      None,
      anchors=Some(plan.reads),
      definitions=Some((plan, ready)),
      opening=Some(bit),
      opened~,
      fail=depth + 1,
    )
    c.leaf_inputs(plan, ready, mask=Some(bit), depth=depth + 1)
    for id, (span, _) in plan.reads {
      if span == i {
        c.leaf_define(plan, id, ready)
      }
    }
    c.lit(1UL)
    c.set(valid)
    c.op(0x0b)
  }
}

///|
/// Seal a nonempty prefix and retry the pending trip with a new
/// validation set. This page turn isn't a failed instruction.
fn Code::retry_batch(c : Code, s : LoopSnapshot, depth : Int32) -> Unit {
  c.lit(1UL)
  c.set(s.active + 1)
  if c.count_aborts {
    // A page turn is internal. Count its trip on re-entry.
    let slot = c.imported_globals() + 1
    c.with_index(0x23, slot)
    c.raw(b"\x42\x01\x7d")
    c.with_index(0x24, slot)
  }
  c.with_index(0x0c, depth)
}

///|
fn Code::leaf_displace(
  c : Code,
  s : LoopSnapshot,
  i : Int32,
  interval : Int32,
  depth : Int32,
) -> Unit {
  // Keep one displaced read in the spare indexed-word slot.
  // The writer word doubles as the empty marker: the claim
  // already validates all reads on that stripe.
  c.with_index(0x23, c.epoch_global.to_int())
  c.raw(b"\x45")
  c.get(s.active)
  c.lit(1UL << i)
  c.raw(b"\x83\x50\x45\x71\x04\x40")
  let spare = s.words.length() - 1
  let (old, previous) = s.words[spare]
  let (word, stamp) = s.words[i]
  let distinct = c.distinct_stripe(s, i)
  c.get(old)
  c.get(s.words[s.writers[0]].0)
  c.raw(b"\x52\x04\x40")
  c.retry_batch(s, depth + 2 + distinct.to_int())
  c.op(0x0b)
  c.get(word)
  c.set(old)
  c.get(stamp)
  c.set(previous)
  if distinct {
    c.op(0x0b)
  }
  c.get(s.active)
  c.lit((1UL << i).lnot())
  c.op(0x83)
  c.set(s.active)
  c.op(0x0b)
  // A later probe, alias or version check might fail after
  // clobbering the old host pointer. Do not leave a valid tag.
  c.lit(0x100000000UL)
  c.set(interval)
}
