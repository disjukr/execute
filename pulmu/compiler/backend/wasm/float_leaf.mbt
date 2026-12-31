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
  if c.typed is Some(temps) &&
    temps.graph is Some(graph) &&
    c.real_definition(temps, graph, plan, i, node) {
    return
  }
  match node {
    Load(_, _, bytes) => {
      let (span, d) = plan.reads[id]
      c.get(c.slot(@ir.SLOTS + span))
      let offset = d - plan.spans[span].low + plan.field_bias(span)
      if !c.stack_anchor(plan.spans[span], d, offset, bytes) {
        c.mem(loop_load(bytes), 0, offset)
      }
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
/// Arithmetic can use independently proved operand limits. Without
/// a proof use the original 2^-32 through 2^24 interval, or every
/// finite normal for a pure comparison or copy.
/// Check dead loads too. Denormals and signalling NaNs affect status.
fn Code::leaf_inputs(
  c : Code,
  plan : @optimize.FloatLeaf,
  ready : FixedArray[Bool],
  mask~ : UInt64? = None,
  fields~ : UInt64? = None,
  depth~ : Int32 = 0,
) -> Unit {
  let mut magnitude = -1
  for raw, id in plan.reals {
    if fields is Some(active) && (active & plan.fields.unwrap()[raw]) == 0UL {
      continue
    }
    if mask is Some(bits) && (bits & (1UL << plan.reads[raw].0)) == 0UL {
      continue
    }
    c.leaf_define(plan, id, ready)
    if raw != id {
      c.as_float(32, id)
      c.op(0xbb)
      c.as_float(64, raw)
      c.op(0x62)
      c.trip_abort(TRIP_CONVERSION, depth)
    }
    let (low, width) = if plan.limits is Some(limits) {
      limits[id]
    } else if plan.arithmetic_inputs is Some(needed) && !needed[id - @ir.SLOTS] {
      (0x00800000UL, 0x7effffffUL)
    } else {
      (0x2f800000UL, 0x1c000000UL)
    }
    if magnitude < 0 {
      magnitude = c.typed_slot(0x7f)
    }
    // The interval is inclusive and both signed zeros are valid.
    // Keep normal inputs on the unsigned i32 comparison alone.
    c.as_float(32, id)
    c.raw(b"\x8b\xbc")
    c.with_index(0x22, magnitude)
    c.op(0x41)
    c.signed(low.to_int().to_int64())
    c.raw(b"\x6b\x41")
    c.signed(width.to_int().to_int64())
    c.raw(b"\x4b\x04\x40")
    c.with_index(0x20, magnitude)
    c.trip_abort(TRIP_MAGNITUDE, depth + 1)
    c.op(0x0b)
  }
}

///|
/// The two locals following the graph hold the exact step count
/// and a one-hot mask identifying the selected arm.
priv struct LeafHomes {
  count : Int32
  mask : Int32
  first : Int32
  active : Int32
  batch : LeafBatch?
}

///|
fn Code::leaf_guards(
  c : Code,
  plan : @optimize.FloatLeaf,
  guards : Array[(Int32, Bool)],
  ready : FixedArray[Bool],
  depth : Int32,
) -> Unit {
  for guard_ in guards {
    let (flag, sense) = guard_
    c.leaf_define(plan, flag, ready)
    c.value(flag)
    c.op(0x50)
    if !sense {
      c.op(0x45)
    }
    c.trip_abort(TRIP_PATH, depth)
  }
}

///|
/// On reaching a split, only the inputs common to every continuation
/// need to be available. The selected arm opens its remaining spans
/// before any of its own tests, while the earlier samples stay live.
fn leaf_scope(flow : @optimize.LeafFlow, masks : Array[UInt64]) -> UInt64 {
  match flow {
    Guarded(_, next) => leaf_scope(next, masks)
    Fork(_, a, b) => leaf_scope(a, masks) & leaf_scope(b, masks)
    Return(i) => masks[i]
  }
}

///|
fn Code::leaf_choose(
  c : Code,
  plan : @optimize.FloatLeaf,
  flow : @optimize.LeafFlow,
  homes : LeafHomes,
  ready : FixedArray[Bool],
  depth : Int32,
  schedule : (LoopSnapshot, UInt64)?,
  inputs : UInt64,
) -> Unit {
  match flow {
    Guarded(checks, continuation) => {
      let after = if schedule is Some((snapshot, opened)) {
        let needed = leaf_scope(continuation, plan.span_masks)
        let more = needed & opened.lnot()
        let late = more & snapshot.late
        if late != 0UL {
          c.leaf_late(plan, snapshot, ready, late, opened, depth)
        }
        let more = more & late.lnot()
        if more != 0UL {
          c.loop_spans(
            plan.spans,
            Some(snapshot),
            None,
            anchors=Some(plan.reads),
            definitions=Some((plan, ready)),
            opening=Some(more),
            opened=opened | late,
            fail=depth,
          )
          if plan.operand_masks.is_empty() {
            c.leaf_inputs(plan, ready, mask=Some(more), depth~)
          }
        }
        Some((snapshot, needed))
      } else {
        None
      }
      // A new operand can be on an already active page. Require
      // its check exactly once, after opening any dependent span.
      let active = if plan.operand_masks.is_empty() {
        0UL
      } else {
        let required = leaf_scope(continuation, plan.operand_masks)
        let extra = required & inputs.lnot()
        if extra != 0UL {
          c.leaf_inputs(plan, ready, fields=Some(extra), depth~)
        }
        required
      }
      c.leaf_guards(plan, checks, ready, depth)
      c.leaf_choose(plan, continuation, homes, ready, depth, after, active)
    }
    Fork(flag, yes, no) => {
      // A branch consumes the Wasm i32 predicate directly. A later
      // integer use still requests its own zero-extended definition.
      if flag >= @ir.SLOTS &&
        !ready[flag - @ir.SLOTS] &&
        plan.nodes[flag - @ir.SLOTS] is FloatBinary(Predicate(op), 32, a, b) &&
        (op == 0 || op == 1) {
        c.leaf_define(plan, a, ready)
        c.leaf_define(plan, b, ready)
        c.as_float(32, a)
        c.as_float(32, b)
        c.op(if op == 0 { 0x5b } else { 0x5d })
      } else {
        c.leaf_define(plan, flag, ready)
        c.value(flag)
        c.raw(b"\x50\x45")
      }
      c.raw(b"\x04\x40")
      c.leaf_choose(plan, yes, homes, ready.copy(), depth + 1, schedule, inputs)
      c.op(0x05)
      c.leaf_choose(plan, no, homes, ready, depth + 1, schedule, inputs)
      c.op(0x0b)
    }
    Return(arm) => {
      c.get(if homes.batch is Some(b) { b.remaining } else { FUEL })
      c.lit(plan.counts[arm].to_uint64())
      if plan.prefix is Some(p) && p.extra >= 0 {
        c.value(p.extra)
        c.op(0x7c)
      }
      c.tee(homes.count)
      c.op(0x54)
      c.trip_abort(TRIP_BUDGET, depth)
      for i, out in plan.outputs {
        let id = out.values[arm]
        if out.common || id < 0 {
          continue
        }
        c.leaf_define(plan, id, ready)
        c.leaf_output(homes, i, id)
      }
      if !c.arm_steps.is_empty() && !(plan.prefix is Some(p) && p.extra >= 0) {
        if homes.batch is Some(b) {
          c.get(b.arms + arm)
          c.raw(b"\x42\x01\x7c")
          c.set(b.arms + arm)
        } else {
          c.lit(arm.to_uint64())
          c.set(homes.active + 1)
        }
      }
      c.lit(1UL << arm)
      if homes.batch is Some(_) {
        c.get(homes.mask)
        c.op(0x84)
      }
      c.set(homes.mask)
      if schedule is Some((_, opened)) {
        c.lit(opened)
        if homes.batch is Some(_) {
          c.get(homes.active)
          c.op(0x84)
        }
        c.set(homes.active)
      }
    }
  }
}

///|
fn Code::leaf_group(
  c : Code,
  homes : LeafHomes,
  previous : UInt64,
  arms : UInt64,
) -> Unit {
  if previous == arms {
    return
  }
  if previous != 0UL {
    c.op(0x0b)
  }
  if arms != 0UL {
    c.get(homes.mask)
    c.lit(arms)
    c.raw(b"\x83\x50\x45\x04\x40")
  }
}

///|
/// Bounded publication requires a single invariant stack writer, a
/// fixed upper bound on every arm and a pinned mapping reader. The
/// writer's cached page tag is redundant once its address is pinned.
/// Use that local for the unpublished instruction count, initially 0.
fn Code::leaf_writer(
  c : Code,
  plan : @optimize.FloatLeaf,
  pages : Int32,
) -> Int32 {
  guard plan.hold_stack &&
    pages >= 0 &&
    c.low_index() &&
    plan.prefix is Some(p) &&
    p.extra < 0 &&
    plan.counts.all(n => n > 0 && 2UL * n.to_uint64() <= @ir.PUBLISH_INTERVAL) else {
    return -1
  }
  let mut writer = -1
  for i, s in plan.spans {
    if (s.rights & 2) != 0 {
      guard writer < 0 &&
        s.pointer == @ir.SP &&
        s.rights == 3 &&
        (plan.pinned_spans & (1UL << i)) != 0UL else {
        return -1
      }
      writer = i
    }
  }
  if writer < 0 {
    -1
  } else {
    pages + 2 * writer
  }
}

///|
/// An early exit owns a stripe only if a previous trip committed.
/// The failing trip has written nothing. Publish the committed prefix.
fn Code::leaf_release(c : Code, s : LoopSnapshot) -> Unit {
  if s.held >= 0 {
    c.get(s.held)
    c.raw(b"\x50\x45\x04\x40")
    c.loop_release(s, 0, true)
    c.op(0x0b)
  }
}

///|
/// Always leave room for the longest next trip. A new group must
/// acquire the writer again, even with unchanged address metadata.
fn Code::leaf_publish(
  c : Code,
  s : LoopSnapshot,
  count : Int32,
  costs : Array[Int32],
) -> Unit {
  if s.held < 0 {
    c.loop_publish(s)
    return
  }
  let mut longest = 0
  for cost in costs {
    longest = longest.max(cost)
  }
  c.with_index(0x23, c.epoch_global.to_int())
  c.raw(b"\x45\x04\x40")
  c.get(s.held)
  c.get(count)
  c.op(0x7c)
  c.tee(s.held)
  c.lit(@ir.PUBLISH_INTERVAL - longest.to_uint64())
  c.raw(b"\x56\x04\x40")
  c.loop_release(s, 0, true)
  c.lit(0UL)
  c.set(s.held)
  c.raw(b"\x0b\x0b")
}

///|
/// The header can miss before the first commit. The speculative arm
/// then owns neither the incoming flag values nor their recovery tag.
fn Code::leaf_flags(
  c : Code,
  program : @optimize.FlagRecovery?,
  seed : Int32,
) -> Unit {
  if program is Some(recipe) {
    c.get(FUEL)
    c.get(seed)
    c.raw(b"\x52\x04\x40")
    c.flag_values(recipe, seed + 1)
    c.op(0x0b)
  }
}

///|
fn Code::leaf_control(c : Code, relative~ : Bool = false) -> Unit {
  // Masked exceptions, binary32 precision, nearest, sticky PE,
  // no pending exception summary and an empty x87 stack. A balanced
  // relative layout is valid at any TOP, other layouts require zero.
  c.value(@ir.FCW)
  c.lit(0xf3fUL)
  c.op(0x83)
  c.lit(0x3fUL)
  c.op(0x52)
  c.trip_abort(TRIP_CONTROL, 0)
  c.value(@ir.FSW)
  c.lit(if relative { 0x80a0UL } else { 0xb8a0UL })
  c.op(0x83)
  c.lit(0x20UL)
  c.op(0x52)
  c.trip_abort(TRIP_CONTROL, 0)
  c.value(@ir.FTW)
  c.lit(0xffffUL)
  c.op(0x52)
  c.trip_abort(TRIP_CONTROL, 0)
}

///|
fn Code::leaf_window(
  c : Code,
  plan : @optimize.FloatLeaf,
  w : @optimize.LeafWindow,
  snapshot : LoopSnapshot,
  ready : FixedArray[Bool],
) -> Unit {
  let pinned = w.fixed
  // The first sample covers all speculative reads, including
  // the initial equality checks on overwritten stack words.
  c.loop_spans(
    plan.spans,
    Some(snapshot),
    None,
    anchors=Some(plan.reads),
    definitions=Some((plan, ready)),
    opening=Some(pinned),
  )
  for id in w.loads {
    c.leaf_define(plan, id, ready)
  }
  for (id, _) in w.carry {
    c.leaf_define(plan, id, ready)
  }
  for (a, b) in w.checks {
    c.leaf_define(plan, a, ready)
    c.leaf_define(plan, b, ready)
    c.value(a)
    c.op(0xa7)
    c.value(b)
    c.raw(b"\xa7\x47")
    c.trip_abort(TRIP_PATH, 0)
  }
  // Stack words may change on each trip. Only external inputs
  // disjoint from every stack store are safe to lift as a group.
  c.leaf_inputs(plan, ready, mask=Some(pinned & 1UL.lnot()))
  for id, (i, _) in plan.reads {
    if i > 0 && (pinned & (1UL << i)) != 0UL {
      c.leaf_define(plan, id, ready)
    }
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
  rejoin : UInt64?,
  exit_depth~ : Int32 = 0,
  check_epoch~ : Bool = false,
  count_crossings~ : Int32? = None,
  on_commit~ : ((LeafHomes) -> Unit)? = None,
) -> Unit {
  c.publish_word()
  c.raw(b"\x02\x40")
  // Alternate page labels keep their existing guards and resume PC.
  c.value(@ir.PC)
  c.address(entry)
  c.raw(b"\x52\x0d\x00")
  let prepared = if exit_depth > 0 && plan.defer_flags {
    @optimize.leaf_recovery(plan)
  } else {
    None
  }
  let (recovery, plan) = match prepared {
    Some((program, live)) => (Some(program), { ..plan, outputs: live, })
    None => (None, plan)
  }
  let n = plan.spans.length()
  let first = (@ir.SLOTS + n + 2 + (n + 2) / 2).max(FP_TEMP + 1)
  let output = c.slot(first + plan.nodes.length())
  let homes : LeafHomes = {
    count: output,
    mask: output + 1,
    first: output + 2,
    active: output + 2 + plan.outputs.length(),
    batch: None,
  }
  // Only this inner loop has an uninterrupted mapping reader.
  // Re-entry after a precision miss, service or budget stop can
  // reuse Wasm locals but must start with invalid translation tags.
  let pages = if plan.cache_pages { homes.active + 2 } else { -1 }
  let held = c.leaf_writer(plan, pages)
  let window = if exit_depth > 0 && held >= 0 && c.typed is None {
    plan.window()
  } else {
    None
  }
  let grouped = window is Some(w) &&
    c.sparse is None &&
    w.can_batch(plan, entry)
  let (window, late) = if grouped &&
    window is Some(w) &&
    plan.window(optional=true) is Some(broad) {
    (Some({ ..broad, fixed: w.fixed, }), broad.fixed & w.fixed.lnot())
  } else {
    (window, 0UL)
  }
  let plan = if window is Some(w) {
    { ..plan, pinned_spans: w.fixed | late, }
  } else {
    plan
  }
  if pages >= 0 {
    for i, source in plan.pages {
      if interval_reader(plan, i) {
        // 4 GiB is outside the PE32 domain, including guest page zero.
        c.lit(0x100000000UL)
        c.set(pages + 2 * i)
        c.lit(0UL)
        c.set(pages + 2 * i + 1)
      } else if source is None || (late & (1UL << i)) != 0UL {
        c.lit(0UL)
        c.set(pages + 2 * i)
      }
    }
  }
  if plan.pinned_spans != 0UL {
    // Every completed arm assigns a positive count. A fresh entry
    // through the precise path starts a new lifetime for all pointers.
    c.lit(0UL)
    c.set(homes.count)
  }
  // The page cache holds two bounds per span and, for groups, a
  // translation delta after them. Frozen operands must survive the
  // next trip even if a guard fails after some outputs are ready.
  let seed = homes.active + 2 + (if grouped { 3 } else { 2 }) * n
  let batch = if grouped {
    Some(leaf_batch(seed + 8, c.arm_steps.length()))
  } else {
    None
  }
  let homes = { ..homes, batch, }
  if recovery is Some(_) {
    c.get(FUEL)
    c.set(seed)
  }
  if plan.prefix is Some(_) {
    c.raw(b"\x03\x40\x02\x40")
  }
  let mut shortest = plan.counts[0]
  for n in plan.counts {
    shortest = shortest.min(n)
  }
  c.get(FUEL)
  c.lit(shortest.to_uint64())
  c.raw(b"\x54\x0d\x00")
  if !c.arm_steps.is_empty() {
    c.trip_tick(1)
    c.count_aborts = true
  }
  c.leaf_control()
  let snapshot = c.loop_snapshot(
    plan.spans,
    pages~,
    held~,
    active=if batch is Some(_) { homes.active } else { -1 },
    late~,
    crossing=if held >= 0 && plan.resident_pages {
      crossing_reads(plan)
    } else {
      0UL
    },
    roots=if plan.share_stamps { plan.pages } else { [] },
  )
  if c.typed is Some(temps) && temps.reals {
    c.begin_reals(temps, plan)
  }
  c.constants = Some(plan.nodes)
  c.aliases = Some(FixedArray::makei(plan.nodes.length(), i => first + i))
  let initial = if plan.span_masks.is_empty() {
    None
  } else {
    Some(leaf_scope(plan.flow, plan.span_masks))
  }
  let ready = FixedArray::make(plan.nodes.length(), false)
  if plan.prefix is None {
    // A caller can compute a pointer (for example base + 4 * index)
    // even if there are no optional reads or page reuse proofs. Its
    // SSA definition needs the same aliases as the rest of the leaf.
    // A pointer read from an argument uses the same sampled stack
    // word for the address proof and the graph. No data or pointer
    // is shared with a previous or a subsequent invocation.
    c.loop_spans(
      plan.spans,
      Some(snapshot),
      None,
      anchors=Some(plan.reads),
      definitions=Some((plan, ready)),
      opening=initial,
    )
  }
  if plan.prefix is Some(p) {
    let pinned = plan.pinned_spans & late.lnot()
    if window is Some(w) {
      c.get(FUEL)
      c.set(seed + 7)
      c.leaf_window(plan, w, snapshot, ready)
      if batch is Some(b) {
        for i in w.frozen {
          let id = plan.outputs[i].values[0]
          c.leaf_define(plan, id, ready)
          c.leaf_output(homes, i, id)
        }
        c.batch_begin(b, plan, homes, shortest)
        c.get(snapshot.words[snapshot.writers[0]].0)
        c.set(snapshot.words[n].0)
      }
      c.raw(b"\x03\x40\x02\x40")
    } else if pinned != 0UL {
      // Check invariant addresses and their pairwise disjointness on
      // the first trip only. No data or stamp survives publication.
      c.get(homes.count)
      c.raw(b"\x50\x04\x40")
      c.loop_spans(
        plan.spans,
        Some(snapshot),
        None,
        definitions=Some((plan, ready)),
        opening=Some(pinned),
        fail=1,
      )
      c.op(0x0b)
      for i = 0; i < n; i = i + 1 {
        if (pinned & (1UL << i)) == 0UL {
          continue
        }
        if held >= 0 && snapshot.writers[0] == i {
          c.get(held)
          c.raw(b"\x50\x04\x40")
          c.loop_sample(snapshot, i, i + 1, fail=1)
          c.op(0x0b)
        } else {
          c.loop_sample(snapshot, i, i + 1)
        }
      }
    }
    if snapshot.crossing != 0UL && !grouped {
      // Mark the spare empty once per trip, before either arm.
      // This writer already validates every read on its own stripe.
      c.get(snapshot.words[snapshot.writers[0]].0)
      c.set(snapshot.words[n].0)
    }
    // Every changing pointer still checks conflicts with all fixed
    // writers, even if it was numbered before them.
    c.loop_spans(
      plan.spans,
      Some(snapshot),
      None,
      anchors=Some(plan.reads),
      definitions=Some((plan, ready)),
      opening=if pinned == 0UL {
        initial
      } else {
        Some(initial.unwrap_or(0xffffffffffffffffUL) & pinned.lnot())
      },
      opened=pinned,
    )
    c.leaf_guards(plan, p.guards, ready, 0)
    if p.extra >= 0 {
      c.leaf_define(plan, p.extra, ready)
    }
  }
  let inputs = if plan.operand_masks.is_empty() {
    None
  } else {
    Some(leaf_scope(plan.flow, plan.operand_masks))
  }
  let mask = if window is Some(w) {
    Some(
      initial.unwrap_or(0xffffffffffffffffUL) & (w.fixed & 1UL.lnot()).lnot(),
    )
  } else {
    initial
  }
  c.leaf_inputs(plan, ready, mask~, fields=inputs)
  for i, out in plan.outputs {
    if out.common {
      let id = out.values[0]
      c.leaf_define(plan, id, ready)
      if batch is None {
        c.leaf_output(homes, i, id)
      }
    }
  }
  c.leaf_choose(
    plan,
    plan.flow,
    homes,
    ready,
    0,
    initial.map(bits => (snapshot, bits)),
    inputs.unwrap_or(0UL),
  )
  if batch is Some(b) && window is Some(w) {
    c.batch_next(b, w, plan, homes, first)
  }
  c.constants = None
  c.aliases = None
  let stores = if c.typed is Some(temps) && temps.graph is Some(graph) {
    temps.graph = None
    Some((temps, graph.stores))
  } else {
    None
  }
  // This one snapshot spans the caller, the call instruction and
  // the callee. The code epoch must still match while every input
  // generation is live. A miss can still own an earlier trip's stripe.
  if plan.prefix is Some(_) || check_epoch {
    c.raw(b"\x23\x00\xfe\x11\x03\x00")
    c.get(EPOCH)
    c.op(0x52)
    c.trip_abort(TRIP_EPOCH, 0)
  }
  if !c.arm_steps.is_empty() {
    c.count_aborts = false
    if batch is Some(b) {
      c.batch_tick(b, false)
    } else {
      c.trip_tick(2)
    }
  }
  c.loop_claim(
    snapshot,
    false,
    None,
    deferred=initial.map(bits => {
      (
        if batch is Some(_) {
          bits & plan.pinned_spans
        } else {
          bits
        },
        homes.active,
      )
    }),
  )
  let mut open = 0UL
  if window is Some(w) && batch is None {
    // A common dword cannot overlap any other stack output. Until
    // publication its last committed value supplies the next load.
    for (id, i) in w.carry {
      c.get(homes.first + i)
      c.raw(b"\xa7\xad")
      c.set(c.slot(first + id - @ir.SLOTS))
    }
    if !w.once.is_empty() {
      c.get(FUEL)
      c.get(seed + 7)
      c.raw(b"\x51\x04\x40")
      for i in w.once {
        if plan.outputs[i].target is Word(span, d) {
          c.get(c.slot(@ir.SLOTS + span))
          c.get(homes.first + i)
          c.mem(0x3e, 0, d - plan.spans[span].low)
        }
      }
      c.op(0x0b)
    }
  }
  for i, out in plan.outputs {
    if out.target is Word(span, d) {
      if batch is None && window is Some(w) && w.once.contains(i) {
        continue
      }
      c.leaf_group(homes, open, out.arms)
      open = out.arms
      c.get(c.slot(@ir.SLOTS + span))
      if stores is Some((temps, slots)) && slots[i] >= 0 {
        c.with_index(0x20, slots[i])
        c.mem(0x38, 0, d - plan.spans[span].low)
        temps.real_stores += 1
      } else {
        c.get(homes.first + i)
        c.mem(0x3e, 0, d - plan.spans[span].low)
      }
    }
  }
  c.leaf_group(homes, open, 0UL)
  open = 0UL
  if batch is Some(_) {
    c.loop_publish(snapshot)
  } else {
    c.leaf_publish(snapshot, homes.count, plan.counts)
  }
  let mut pending = 0UL
  fn flush_images(next : UInt64) -> Unit {
    if pending != 0UL {
      c.get(FP_PENDING)
      c.lit(pending)
      c.op(0x84)
      c.set(FP_PENDING)
      pending = 0UL
    }
    c.leaf_group(homes, open, next)
    open = next
  }
  for i, out in plan.outputs {
    match out.target {
      Register(slot) => {
        flush_images(0UL)
        c.get(homes.first + i)
        if recovery is Some(_) && slot >= @ir.CF && slot <= @ir.OF {
          c.set(seed + 1 + slot - @ir.CF)
        } else {
          c.set(VALUE + slot)
        }
      }
      Image(cell) => {
        if out.arms != open {
          flush_images(out.arms)
        }
        if exit_depth > 0 {
          // Both returns have empty TOP-zero stacks. Use the same
          // compressed cell representation as the adjoining x87
          // expressions, including cells vacated by an earlier trip.
          c.get(homes.first + i)
          c.set(VALUE + @ir.ST + 2 * cell)
          pending = pending | (1UL << (cell * 8))
        } else {
          c.fp_expand(VALUE + @ir.ST + 2 * cell, homes.first + i, false)
        }
      }
      Word(_, _) => ()
    }
  }

  flush_images(0UL)
  if batch is Some(b) && count {
    c.batch_tick(b, true)
  } else if count {
    let variable = plan.prefix is Some(p) && p.extra >= 0
    c.trip_commit(homes.active + 1, if variable { homes.count } else { -1 })
  }
  if plan.prefix is Some(p) {
    // This iteration is completely committed. A changed RET, an
    // insufficient remaining budget or a failed guard on the next
    // iteration must yield the actual committed PC and count.
    c.get(FUEL)
    c.get(homes.count)
    c.op(0x7d)
    c.set(FUEL)
    // A new generation after a completed crossing may no longer
    // enter the next caller block, including on a rotated cycle.
    c.raw(b"\x23\x00\xfe\x11\x03\x00")
    c.get(EPOCH)
    c.op(0x52)
    c.get(FUEL)
    c.raw(b"\x50\x45\x71\x04\x40")
    c.leaf_release(snapshot)
    c.leaf_flags(recovery, seed)
    if exit_depth > 0 {
      c.lit(9UL)
      c.set(STOP)
      c.with_index(
        0x0c,
        exit_depth + 4 + (if window is Some(_) { 2 } else { 0 }),
      )
    } else {
      c.get(FRAME)
      c.lit(9UL)
      c.mem(0x37, 3, @ir.SLOTS * 8)
      c.get(FRAME)
      c.lit(0UL)
      c.mem(0x37, 3, (@ir.SLOTS + 1) * 8)
      c.get(BUDGET)
      c.get(FUEL)
      c.raw(b"\x7d\x0f")
    }
    c.op(0x0b)
    c.value(@ir.PC)
    c.address(p.return_pc)
    c.op(0x51)
    c.get(FUEL)
    c.lit(shortest.to_uint64())
    c.raw(b"\x5a\x71")
    if batch is Some(_) {
      c.raw(b"\x45\x0d\x00")
      c.get(homes.active + 1)
      c.raw(b"\x50\x0d\x00")
      // Keep the pinned translations, but require the *next* even
      // generation on the next claim. Stop before saturation.
      let stamp = snapshot.words[snapshot.writers[0]].1
      c.get(stamp)
      c.raw(b"\x42\x02\x7c")
      c.tee(stamp)
      c.raw(b"\x42\x7e\x51\x0d\x00")
      if !c.arm_steps.is_empty() {
        c.trip_tick(1)
      }
      c.raw(b"\x0c\x01\x0b\x0b")
    } else if window is Some(_) {
      // Every successful backedge returns to an empty x87 stack
      // without changing FCW, TOP, sticky PE or exception summary.
      // Reopen all spans after publishing the shared writer.
      c.raw(b"\x45\x0d\x00")
      c.with_index(0x23, c.epoch_global.to_int())
      c.raw(b"\x45")
      c.get(held)
      c.raw(b"\x50\x71\x0d\x03")
      if !c.arm_steps.is_empty() {
        c.trip_tick(1)
      }
      c.raw(b"\x0c\x01\x0b\x0b")
    } else {
      c.raw(b"\x0d\x01")
    }
    c.raw(b"\x0b\x0b")
    c.leaf_release(snapshot)
    c.leaf_flags(recovery, seed)
    if exit_depth > 0 {
      // The graph and the precise labels share the same locals.
      // On a miss only the actual head and RET continuation may
      // resume inside the component. All other PCs use dispatch.
      c.yield_if_spent(exit_depth + 1)
      c.value(@ir.PC)
      c.address(entry)
      c.op(0x52)
      if rejoin is Some(pc) {
        c.value(@ir.PC)
        c.address(pc)
        c.raw(b"\x52\x71")
      }
      c.raw(b"\x04\x40")
      c.lit(1UL)
      c.set(STOP)
      c.with_index(0x0c, exit_depth + 2)
      c.op(0x0b)
      c.open_stack(c.stack_fields, true)
      c.op(0x0b)
      return
    }
    c.get(BUDGET)
    c.get(FUEL)
    c.op(0x52)
    // A cold iteration starts at its own verified root. An
    // unexpected RET must rejoin through its actual binding.
    c.get(FUEL)
    c.op(0x50)
    c.value(@ir.PC)
    c.address(rejoin.unwrap_or(entry))
    c.raw(b"\x52\x72\x71\x04\x40")
    c.get(FRAME)
    c.get(FUEL)
    c.raw(b"\x50\x45\xad")
    c.mem(0x37, 3, @ir.SLOTS * 8)
    c.get(FRAME)
    c.lit(0UL)
    c.mem(0x37, 3, (@ir.SLOTS + 1) * 8)
    c.get(BUDGET)
    c.get(FUEL)
    c.raw(b"\x7d\x0f\x0b\x0b")
    return
  }
  // Do not materialize the cold arm's frame inputs or save unchanged
  // registers in its common epilogue. The return target is already in
  // PC. Budget exhaustion takes precedence over the external transfer.
  // Only a completely committed transfer has avoided both dispatches.
  // A failed speculation leaves the ordinary wrapper to charge its own.
  if on_commit is Some(observe) {
    observe(homes)
  }
  if count_crossings is Some(slot) {
    c.increment_crossing(slot)
    c.increment_crossing(slot + 1)
  }
  if !c.returning_stop() {
    c.get(FRAME)
  }
  c.get(BUDGET)
  c.get(homes.count)
  c.raw(b"\x52\xad")
  if c.returning_stop() {
    c.set(STOP)
    c.save_boundary()
  } else {
    c.mem(0x37, 3, @ir.SLOTS * 8)
    c.get(FRAME)
    c.lit(0UL)
    c.mem(0x37, 3, (@ir.SLOTS + 1) * 8)
  }
  c.get(homes.count)
  c.private_results()
  c.raw(b"\x0f\x0b")
}
