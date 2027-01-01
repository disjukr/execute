// SPDX-License-Identifier: MIT

///|
/// Compare translated bytes, not guest addresses. For [a,a+n) and
/// [b,b+m), 1-n <= a-b < m detects partial and complete overlaps.
/// On a hit return to the original header before the first store.
fn Code::guard_prior_store(
  c : Code,
  store : @ir.Store,
  pointer : Int32,
  width : Int32,
  allow_exact~ : Bool = false,
) -> Unit {
  c.value(store.address)
  c.value(pointer)
  c.op(0x7d)
  if store.bytes > 1 {
    c.lit((store.bytes - 1).to_uint64())
    c.op(0x7c)
  }
  c.lit((store.bytes + width - 1).to_uint64())
  c.op(0x54)
  if allow_exact && store.bytes == width {
    c.value(store.address)
    c.value(pointer)
    c.raw(b"\x52\x71")
  }
  c.raw(b"\x0d\x00")
}

///|
/// A record used by many iterations is checked as a whole. With a
/// varying base, retranslate just the member on a neighbouring page.
/// A single operand spanning two pages always takes the scalar path.
fn Code::trip_pointer(
  c : Code,
  id : Int32,
  addr : Int32,
  width : Int32,
  probes : Map[Int32, @optimize.TripProbe]?,
  writes : Bool,
) -> Unit {
  let mut read_cache = !writes
  let mut shift = 0
  let mut size = width
  if probes is Some(table) && table.get(id) is Some(group) {
    if group.anchor != id {
      let recheck = !group.single_page && group.delta != 0
      if recheck {
        c.value(group.anchor)
        c.lit(4095UL)
        c.op(0x83)
        if group.delta > 0 {
          c.lit((4092 - group.delta).to_uint64())
          c.op(0x56)
        } else {
          c.lit((-group.delta).to_uint64())
          c.op(0x54)
        }
        c.raw(b"\x04\x7e")
        c.value(addr)
        c.set(MOVE_ADDRESS)
        c.indexed_pointer(width, TARGET, depth=1, read_cache~)
        c.op(0x05)
      }
      c.value(group.anchor)
      if group.delta != 0 {
        c.lit(group.delta.to_int64().reinterpret_as_uint64())
        c.op(0x7c)
      }
      if recheck {
        c.op(0x0b)
      }
      return
    }
    // A load can be the first access to a span that a later
    // instruction writes through the same physical pointer.
    read_cache = !group.writes
    if group.single_page {
      shift = -group.low
      size = group.high - group.low
    }
  }
  c.value(addr)
  if shift != 0 {
    c.lit(shift.to_uint64())
    c.op(0x7d)
  }
  c.set(MOVE_ADDRESS)
  c.indexed_pointer(size, TARGET, read_cache~)
  if shift != 0 {
    c.lit(shift.to_uint64())
    c.op(0x7c)
  }
}

///|
/// A failed probe branches to the untouched header. All memory reads
/// precede the ordered stores, including for aliased virtual mappings.
/// The backedge alone commits and consumes its exact path length.
fn Code::branch_trip(
  c : Code,
  plan : @optimize.BranchTrip,
  rows : FixedArray[Int32]?,
) -> Unit {
  fn transfer(index : Int32) -> Int32 {
    let row = match rows {
      Some(offsets) => offsets[index]
      None => index
    }
    c.imported_globals() + row
  }
  // A split header can be a single MOV whose scalar path assumes
  // positive fuel. Reserve a step even on an exact backedge budget.
  let minimum = plan.budget + (plan.fixed is Some(_)).to_int()
  let step = plan.step
  let prior = c.typed
  c.publish_word()
  c.raw(b"\x02\x40")
  c.get(FUEL)
  c.lit(minimum.to_uint64())
  c.raw(b"\x54\x0d\x00")
  if plan.fixed is Some(_) && plan.updates is None {
    // Wait for two trips before probing. Short chains often end on
    // the first or second lookup. This fuel sample shares the pointer
    // walk's backoff slot. Coincidences cannot bypass a safety check.
    // From zero, the initial subtraction wraps above the interval.
    c.get(WALK_RETRY)
    c.get(FUEL)
    c.op(0x7d)
    c.lit(2UL * plan.budget.to_uint64())
    c.raw(b"\x56\x04\x40")
    c.get(FUEL)
    c.set(WALK_RETRY)
    c.raw(b"\x0c\x01\x0b")
    c.get(WALK_RETRY)
    c.get(FUEL)
    c.op(0x7d)
    c.lit(2UL * plan.budget.to_uint64())
    c.raw(b"\x52\x0d\x00")
  }
  if plan.floats is Some(_) {
    c.leaf_control(relative=true)
  }
  c.guard_segments(plan.segments, fallback=true)
  c.indexed_guard()
  c.get(FUEL)
  c.set(ACQUIRED_FUEL)
  c.constants = Some(step.nodes)
  // Predicates, captures and counters are additional uses outside
  // the compacted step. Keep them out of single-use expression trees.
  c.stack = stack_values(step)
  if c.stack is Some(uses) {
    fn pin(id : Int32) -> Unit {
      if id >= @ir.SLOTS {
        uses[id - @ir.SLOTS] = -1
      }
    }
    pin(plan.repeat)
    if plan.updates is Some(u) {
      pin(u.keep)
      for _, read in u.reads {
        if read.forwarded is Some(value) {
          pin(value)
        }
        for store in read.select {
          pin(store.value)
        }
      }
    }
    pin(plan.debit)
    for (_, id) in plan.votes {
      pin(id)
    }
    if plan.flags is Some(flags) {
      for id in flags.capture {
        pin(id)
      }
    }
    let words = TypedLocals::new(reals=false)
    c.typed = Some(words)
    words.start(step, uses, None)
  }
  // Move invariant translation probes ahead of the loop, preserving
  // the original order of guest reads. A miss before the loop falls
  // through to the public header with the entire budget intact.
  let probes = plan.updates.map(u => u.probes)
  // Translate each page at most once. Only the delta to its physical
  // frame survives the preheader. The load itself stays in guest order.
  let frames : Map[UInt64, Int32] = Map([])
  for _, page in plan.pages {
    if frames.contains(page) {
      continue
    }
    let delta = c.typed_slot(0x7e)
    c.lit(page)
    c.set(MOVE_ADDRESS)
    c.indexed_pointer(4096, TARGET, read_cache=true)
    c.lit(page)
    c.op(0x7d)
    c.with_index(0x21, delta)
    frames[page] = delta
  }
  fn emit(preheader : Bool) -> Unit {
    for i, node in step.nodes {
      let id = @ir.SLOTS + i
      if plan.updates is Some(u) {
        if !preheader && id == u.first {
          c.value(u.keep)
          c.raw(b"\x50\x0d\x00")
        }
        if preheader != u.fixed[id] {
          continue
        }
      }
      if (plan.flags is Some(flags) && !flags.early[id]) ||
        (c.stack is Some(uses) && uses[i] == 1) {
        continue
      }
      match node {
        Literal(_) | CodeAddress(_) => continue
        Check(addr, width, _, writes) =>
          if plan.pages.get(id) is Some(page) {
            c.with_index(0x20, frames[page])
            c.value(addr)
            c.op(0x7c)
          } else {
            c.trip_pointer(id, addr, width, probes, writes)
          }
        Load(pointer, _, width) =>
          if plan.updates is Some(u) {
            c.word_read(u.reads[pointer], pointer, width)
          } else {
            c.value(pointer)
            c.mem(loop_load(width), 0, 0)
          }
        _ => {
          if c.save_word(i) {
            continue
          }
          c.node(node, 0, id)
        }
      }
      c.set(c.slot(id))
      if plan.floats is Some(fp) && fp.inputs[id] {
        // Test the unsigned magnitude in one interval. A zero
        // of either sign is exact even below the lower bound.
        let (low, width) = fp.limits
        c.value(id)
        c.lit(0x7fffffffUL)
        c.op(0x83)
        c.tee(TARGET)
        c.lit(low)
        c.op(0x7d)
        c.lit(width)
        c.op(0x56)
        c.get(TARGET)
        c.raw(b"\x50\x45\x71\x0d\x00")
      }
    }
  }
  if plan.updates is Some(_) {
    emit(true)
  }
  c.raw(b"\x03\x40\x02\x40")
  emit(false)
  c.value(plan.repeat)
  c.raw(b"\x50\x0d\x00")
  for store in step.stores {
    c.value(store.address)
    c.value(store.value)
    c.mem(
      match store.bytes {
        1 => 0x3c
        2 => 0x3d
        _ => 0x3e
      },
      0,
      0,
    )
  }
  for (index, value) in plan.votes {
    let id = transfer(index)
    c.with_index(0x23, id)
    c.value(value)
    c.op(0x7c)
    c.with_index(0x24, id)
  }
  c.get(FUEL)
  c.value(plan.debit)
  c.op(0x7d)
  c.set(FUEL)
  if plan.flags is Some(flags) {
    for i, id in flags.capture {
      c.value(id)
      c.set(FLAG_COPY + i)
    }
    c.assign(flags.live)
  } else {
    c.assign(step.writes)
  }
  c.typed = prior
  c.stack = None
  c.constants = None
  c.get(FUEL)
  // The caller's exclusive lease pins private pages for this
  // invocation. We published inherited stripes before the probes,
  // and no trip acquires a lock or calls out. There is no stripe to
  // release at the periodic publication limit.
  c.lit(minimum.to_uint64())
  c.raw(b"\x5a\x0d\x01\x0b\x0b")
  if plan.fixed is Some(votes) && !votes.is_empty() {
    // No self-edge can run concurrently with this private cycle.
    // Reuse its counter to publish each visited edge only once.
    c.get(ACQUIRED_FUEL)
    c.get(FUEL)
    c.op(0x7d)
    c.lit(plan.budget.to_uint64())
    c.op(0x80)
    c.set(ROUTE_FUEL)
    for (index, word) in votes {
      let id = transfer(index)
      c.with_index(0x23, id)
      c.get(ROUTE_FUEL)
      if word != 1UL {
        c.lit(word)
        c.op(0x7e)
      }
      c.op(0x7c)
      c.with_index(0x24, id)
    }
  }
  // A miss during the first attempt preserves the incoming flags
  // and pending ST images. Publish only a completed backedge.
  if plan.flags is Some(_) || plan.floats is Some(_) {
    c.get(FUEL)
    c.get(ACQUIRED_FUEL)
    c.raw(b"\x52\x04\x40")
    if plan.flags is Some(flags) {
      c.flag_values(flags.recover, FLAG_COPY)
    }
    if plan.floats is Some(fp) {
      c.commit_cells(c.cells.unwrap(), 0, fp.images, 0UL)
    }
    c.op(0x0b)
  }
  c.op(0x0b)
}
