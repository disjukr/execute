// SPDX-License-Identifier: MIT

///|
/// A negative last use denotes a dead definition. Indexed reads
/// remain roots even when an architectural assignment becomes dead.
/// The caller checks every fixed span, including dead loads.
fn loop_homes(
  plan : @optimize.LoopBody,
  scratch : Int32,
  carry : Bool,
  vectors : @optimize.LoopVectors?,
  separate~ : Bool = false,
  checked~ : Bool,
) -> FixedArray[Int32] {
  let end = plan.nodes.length()
  let last = FixedArray::make(end, -1)
  fn retain(id : Int32, at : Int32) -> Unit {
    if id >= @ir.SLOTS {
      let i = id - @ir.SLOTS
      last[i] = last[i].max(at)
    }
  }
  for (_, id) in plan.writes {
    retain(id, end)
  }
  for i, store in plan.stores {
    if vectors is Some(v) && v.packs.any(p => p.first <= i && i < p.first + 4) {
      continue
    }
    retain(store.value, end)
  }
  if vectors is Some(v) {
    for id in v.inputs {
      retain(id, end)
    }
  }
  for id, read in plan.reads {
    if read is Indexed(_) {
      retain(id, id - @ir.SLOTS)
    }
  }
  for i = end - 1; i >= 0; i = i - 1 {
    // A dead XMM result can still raise an exception.
    if last[i] < 0 &&
      (
        plan.nodes[i] is Float4(_, _, _, _, _, _) ||
        (checked && plan.nodes[i] is FloatEval(_, _, _, _, _, _))
      ) {
      last[i] = i
    }
    if last[i] >= 0 &&
      !(vectors is Some(v) && v.outputs.contains(i + @ir.SLOTS)) {
      plan.nodes[i].each_input(id => retain(id, i))
    }
  }
  let homes = FixedArray::make(end, 0)
  let free = []
  let mut next = scratch
  if carry {
    // A definition appearing late in the old schedule can still
    // dominate the new loop. Its home cannot be borrowed earlier.
    for id, _ in plan.cells {
      let i = id - @ir.SLOTS
      if last[i] >= 0 {
        last[i] = end
        homes[i] = next
        next += 1
      }
    }
  }
  for i, node in plan.nodes {
    if homes[i] != 0 || last[i] < 0 || node is (Literal(_) | CodeAddress(_)) {
      continue
    }
    // Exit-only work runs after the latch. Its operands and vector
    // outputs must outlive the original last-use order.
    if separate || (vectors is Some(v) && v.outputs.contains(i + @ir.SLOTS)) {
      homes[i] = next
      next += 1
      continue
    }
    node.each_input(id => {
      let j = id - @ir.SLOTS
      if j >= 0 && homes[j] != 0 && last[j] == i {
        // Consume the last-use record exactly once, even for x+x.
        last[j] = -1
        free.push(homes[j])
      }
    })
    homes[i] = match free.pop() {
      Some(home) => home
      None => {
        next += 1
        next - 1
      }
    }
    if last[i] == i {
      free.push(homes[i])
    }
  }
  homes
}

///|
fn loop_load(width : Int32) -> Int32 {
  match width {
    1 => 0x31
    2 => 0x33
    4 => 0x35
    _ => 0x29
  }
}

///|
fn Code::span_address(
  c : Code,
  spans : Array[@optimize.ArraySpan],
  span : @optimize.ArraySpan,
  anchors : Map[Int32, (Int32, Int32)]?,
  definitions : (@optimize.FloatLeaf, FixedArray[Bool])?,
) -> Unit {
  c.lit(span.low.to_int64().reinterpret_as_uint64())
  for (reg, scale) in span.terms {
    if definitions is Some((plan, ready)) {
      // The producer's stripe was sampled before dereferencing
      // its data. Compute and retain the full address expression
      // once, including an index selected at a branch join.
      c.leaf_define(plan, reg, ready)
      c.value(reg)
    } else if anchors is Some(inputs) && inputs.get(reg) is Some((parent, d)) {
      c.get(c.slot(@ir.SLOTS + parent))
      let offset = d - spans[parent].low
      if !c.stack_anchor(spans[parent], d, offset, 4) {
        c.mem(0x35, 0, offset)
      }
    } else {
      c.value(reg)
    }
    if scale != 1UL {
      c.lit(scale)
      c.op(0x7e)
    }
    c.op(0x7c)
  }
  if span.narrow {
    c.raw(b"\xa7\xad")
  }
  c.set(MOVE_ADDRESS)
}

///|
/// Validate physical intervals, not merely guest bases. Disjoint
/// fields can share one page. The first dependent read below guards
/// the whole input page against the writable intervals separately.
/// Only a straight-line plan that preserves all cross-span dependencies
/// can set ordered and omit the pairwise disjointness tests.
fn Code::loop_spans(
  c : Code,
  spans : Array[@optimize.ArraySpan],
  snapshot : LoopSnapshot?,
  window : LoopWindow?,
  anchors~ : Map[Int32, (Int32, Int32)]? = None,
  definitions~ : (@optimize.FloatLeaf, FixedArray[Bool])? = None,
  private32~ : Bool = false,
  ordered~ : Bool = false,
  opening~ : UInt64? = None,
  opened~ : UInt64 = 0UL,
  fail~ : Int32 = 0,
) -> Unit {
  for i, span in spans {
    if opening is Some(mask) && (mask & (1UL << i)) == 0UL {
      continue
    }
    c.span_address(spans, span, anchors, definitions)
    let width = span.high - span.low
    let pointer = c.slot(@ir.SLOTS + i)
    let interval = if definitions is Some((plan, _)) &&
      interval_reader(plan, i) &&
      window is None &&
      snapshot is Some(s) &&
      s.pages >= 0 {
      s.pages + 2 * i
    } else {
      -1
    }
    // A grouped loop reserves one extra local per span. A hit stays on
    // this page, so adding the translation delta also handles a change
    // in the low twelve bits without depending on the previous pointer.
    let bias = if interval >= 0 && snapshot is Some(s) && s.active >= 0 {
      s.pages + 2 * spans.length() + i
    } else {
      -1
    }
    if interval >= 0 {
      c.span_hit(interval, pointer, bias)
    }
    let depth = fail + (interval >= 0).to_int()
    if snapshot is Some(s) {
      if interval >= 0 && s.active >= 0 {
        c.leaf_displace(s, i, interval, depth)
      }
      if definitions is Some((plan, _)) &&
        !plan.pages.is_empty() &&
        plan.pages[i] is Some(page) {
        c.span_reuse(plan, page, s, i, depth)
      } else {
        let cache = if interval >= 0 ||
          s.pages < 0 ||
          (s.late & (1UL << i)) != 0UL ||
          (s.held >= 0 && s.writers[0] == i) {
          -1
        } else {
          s.pages + 2 * i
        }
        let resident = definitions is Some((leaf, _)) && leaf.resident_pages
        if (s.crossing & (1UL << i)) != 0UL {
          c.span_pair(width, pointer, i, s, depth)
        } else if anchors is Some(_) &&
          span.narrow &&
          span.terms is [(@ir.SP, 1UL)] &&
          span.rights is (1 | 2 | 3) &&
          width > 0 &&
          width <= 4096 &&
          cache < 0 &&
          c.role is Private({ page: Some(site), .. }) {
          // This is the independent, non-looping prelude. Only a
          // pinned private mapping may skip the ordinary stripe probe.
          c.raw(b"\x02\x7e\x02\x40")
          c.receive_page(site, width, span.rights)
          c.raw(b"\x0c\x01\x0b")
          c.span_probe(span, s.words[i].0, depth + 1, cache~, resident~)
          c.op(0x0b)
        } else {
          c.span_probe(span, s.words[i].0, depth, cache~, resident~)
        }
      }
    } else if private32 {
      c.indexed_pointer(
        width,
        TARGET,
        read_cache=window is Some(_) && span.rights == 1,
      )
    } else {
      c.range_pointer(width, span.rights)
    }
    c.set(pointer)
    if window is Some(w) {
      c.loop_room(w, span)
    }
    // Function inputs can contain pointers into subsequent spans.
    // Sample this stripe before dereferencing any of them.
    if interval < 0 && anchors is Some(_) && snapshot is Some(s) {
      c.loop_sample(s, i, i + 1, fail~)
    }
    // A later stage may open an earlier numbered read. Compare it
    // with every writer already active, in either numbering order.
    let end = if opening is Some(_) { spans.length() } else { i }
    for j in 0..<end {
      if opening is Some(mask) {
        let bit = 1UL << j
        if (opened & bit) == 0UL && (j >= i || (mask & bit) == 0UL) {
          continue
        }
      }
      let old = spans[j]
      if !ordered && ((old.rights | span.rights) & 2) != 0 {
        let other = c.slot(@ir.SLOTS + j)
        if old.stride != span.stride && window is Some(w) {
          c.loop_convergence(w, pointer, other)
        }
        // Positive, validated physical spans [a, a + n) and [b, b + m)
        // overlap exactly when 1 - n <= a - b < m. Shift this interval
        // to zero so a too-small difference wraps above the unsigned
        // bound. The offsets include any folded field or partial write.
        let n = overlap_length(definitions, i, width)
        let m = overlap_length(definitions, j, old.high - old.low)
        let delta = span_bias(definitions, i) - span_bias(definitions, j)
        let bias = n - 1UL + delta
        c.get(pointer)
        c.get(other)
        c.op(0x7d)
        if bias != 0UL {
          c.lit(bias)
          c.op(0x7c)
        }
        c.lit(n + m - 1UL)
        c.op(0x54)
        c.trip_abort(TRIP_OVERLAP, depth)
      }
    }
    if interval >= 0 && definitions is Some(leaf) && snapshot is Some(s) {
      // Keep the original even stamp on interval hits. The commit
      // still checks it after every read. A changing sibling could
      // have supplied the original sample, so only the invariant
      // writer can be a source for this optimization.
      let cached = s.active >= 0 ||
        (
          s.held >= 0 &&
          (
            s.roots.is_empty() ||
            s.roots[i] is None ||
            (s.roots[i] is Some(page) && page.source == s.writers[0])
          )
        )
      if cached {
        c.loop_sample(s, i, i + 1, fail=depth)
      }
      if bias >= 0 {
        c.get(pointer)
        c.get(MOVE_ADDRESS)
        c.op(0x7d)
        c.set(bias)
      }
      c.span_interval(interval, pointer, width, leaf)
      if !cached {
        c.loop_sample(s, i, i + 1, fail~)
      }
    }
  }
}

///|
/// The mapping reader guarantees a stable translation, but the
/// decoded index can change at each read. Every byte must stay on
/// the certified page. An unsigned subtraction also catches underflow.
fn Code::loop_index(
  c : Code,
  spans : Array[@optimize.ArraySpan],
  address : Int32,
  width : Int32,
  first : Bool,
  snapshot : LoopSnapshot?,
  window : LoopWindow?,
) -> Unit {
  let tag = c.slot(@ir.SLOTS + spans.length())
  let page = tag + 1
  c.value(address)
  c.set(MOVE_ADDRESS)
  if first {
    let skip = (window is Some(_)).to_int()
    if window is Some(w) {
      c.raw(b"\x02\x40")
      c.get(w.done)
      c.raw(b"\x50\x45\x0d\x00")
    }
    c.get(MOVE_ADDRESS)
    c.lit(0xfffffffffffff000UL)
    c.op(0x83)
    c.set(tag)
    if snapshot is Some(s) {
      let i = spans.length()
      c.array_probe(width, 1, s.words[i].0, fail=skip)
      c.loop_sample(s, i, i + 1, fail=skip)
    } else {
      c.range_pointer(width, 1)
    }
    c.lit(0xfffffffffffff000UL)
    c.op(0x83)
    c.set(page)
    for i, span in spans {
      if (span.rights & 2) != 0 {
        c.get(c.slot(@ir.SLOTS + i))
        c.get(page)
        c.raw(b"\x7d")
        c.lit(4096UL)
        c.op(0x54)
        c.with_index(0x0d, skip)
      }
    }
    if window is Some(_) {
      c.op(0x0b)
    }
  }
  c.get(MOVE_ADDRESS)
  c.get(tag)
  c.op(0x7d)
  if !first || window is Some(_) {
    c.tee(TARGET)
    c.lit((4096 - width).to_uint64())
    c.raw(b"\x56\x0d\x00")
    c.get(TARGET)
  }
  c.get(page)
  c.op(0x7c)
}

///|
fn Code::loop_fp_guard(
  c : Code,
  plan : @optimize.LoopBody,
  snapshot : LoopSnapshot?,
) -> Unit {
  if snapshot is None {
    c.with_index(0x23, c.epoch_global.to_int())
    c.raw(b"\x45\x0d\x00")
  }
  c.value(@ir.MXCSR)
  c.lit(0x7020UL)
  c.op(0x83)
  c.lit(0x1020UL)
  c.raw(b"\x52\x0d\x00")
  for id in plan.guards {
    // 2^-35 <= |x| <= 2^2. At most 23 additional fractional
    // bits give the -58 exponent used by the precision proof.
    c.value(id)
    c.raw(b"\xa7")
    c.lit(0x7fffffffUL)
    c.raw(b"\xa7\x71")
    c.lit(0x2e000000UL)
    c.raw(b"\xa7\x6b")
    c.lit(0x40800000UL - 0x2e000000UL)
    c.raw(b"\xa7\x4b\x0d\x00")
  }
}

///|
/// A failed lane must leave the complete previous trip visible. Any
/// packed operation records PE itself. Scalar operations discard only
/// an already masked, sticky PE, or prove exact integer inputs below.
fn Code::walk_float32(c : Code, plan : @optimize.LoopBody) -> (Bool, Int32?) {
  let mut packed = false
  let mut scalar = false
  let mut words = true
  for node in plan.nodes {
    match node {
      Float4(_, _, _, _, _, _) => packed = true
      FloatEval(code, _, _, _, _, _) => {
        scalar = true
        if ((code >> 5) & 7) != @fp.I32 {
          words = false
        }
      }
      _ => ()
    }
  }
  guard packed || scalar else { return (false, None) }
  c.value(@ir.MXCSR)
  if !packed && words {
    // Every dword in [-2^24, 2^24] is exactly representable as f32.
    // Compare the biased unsigned word with 2^25. When PE is masked
    // and already set, permit the full range instead.
    let limit = c.typed_slot(0x7f)
    c.lit(0x6000UL)
    c.raw(b"\x83\x50\x45\x0d\x00\x41\x7f\x41")
    c.signed(1L << 25)
    c.value(@ir.MXCSR)
    c.lit(0x1020UL)
    c.op(0x83)
    c.lit(0x1020UL)
    c.raw(b"\x51\x1b")
    c.with_index(0x21, limit)
    return (true, Some(limit))
  }
  c.lit(if scalar { 0x7020UL } else { 0x7000UL })
  c.op(0x83)
  c.lit(if scalar { 0x1020UL } else { 0x1000UL })
  c.raw(b"\x52\x0d\x00")
  (true, None)
}

///|
/// Enclose the ordinary precise emitter in the remaining outer block.
/// Every miss branches out of the inner block with no guest effects.
/// Success joins the original link, polling and budget accounting.
fn Code::loop_body(
  c : Code,
  plan : @optimize.LoopBody,
  flags : Int32,
  pc : UInt64,
  vectors : @optimize.LoopVectors?,
  private32~ : Bool = false,
  ordered~ : Bool = false,
  segments~ : Int32 = 0,
) -> (Int32, Int32) {
  let mut lifted = 0
  let snapshot = if private32 {
    c.publish_word()
    None
  } else if (flags & 4) != 0 {
    c.publish_word()
    Some(c.loop_snapshot(plan.spans))
  } else {
    None
  }
  c.raw(b"\x02\x40\x02\x40")
  c.get(FUEL)
  c.lit(plan.count.to_uint64())
  c.raw(b"\x54\x0d\x00")
  if private32 {
    c.guard_segments(segments, fallback=true)
    c.indexed_guard()
  } else {
    c.loop_fp_guard(plan, snapshot)
  }
  let n = plan.spans.length()
  let scratch = if snapshot is Some(_) {
    @ir.SLOTS + n + 2 + (n + 2) / 2
  } else {
    @ir.SLOTS + n + 1
  }
  let (checked, exact_words) = if private32 {
    c.walk_float32(plan)
  } else {
    (false, None)
  }
  let window = if private32 || (snapshot is Some(_) && (flags & 8) != 0) {
    c.loop_window(plan, scratch)
  } else {
    None
  }
  if window is Some(w) {
    c.lit(4096UL)
    c.set(w.room)
  }
  c.loop_spans(plan.spans, snapshot, window, private32~, ordered~)
  for i, offset in plan.aligned {
    c.get(c.slot(@ir.SLOTS + i))
    if offset != 0 {
      c.lit(offset.to_uint64())
      c.op(0x7c)
    }
    c.lit(15UL)
    c.raw(b"\x83\x50\x45\x0d\x00")
  }
  if snapshot is Some(s) {
    c.loop_sample(s, 0, n)
  }
  let tiled = window is Some(_)
  let homes = loop_homes(
    plan,
    scratch + tiled.to_int(),
    tiled,
    vectors,
    separate=private32 && tiled,
    checked~,
  )
  let repeat = if private32 && tiled {
    Some(walk_carry(plan, homes, pc, complete=checked))
  } else {
    None
  }
  if tiled && repeat is None {
    // Initial words are read only after all fixed spans and versions
    // are known. Each has its own home across the entire inner loop.
    for id, cell in plan.cells {
      let home = homes[id - @ir.SLOTS]
      if home != 0 {
        lifted += 1
        c.get(c.slot(@ir.SLOTS + cell.span))
        c.mem(loop_load(cell.bytes), 0, 0)
        c.set(c.slot(home))
      }
    }
  }
  if repeat is Some(_) {
    c.get(FUEL)
    c.set(ACQUIRED_FUEL)
    c.loop_limit(plan.count)
    c.raw(b"\x03\x40")
  } else if window is Some(w) {
    c.lit(0UL)
    c.set(w.done)
    c.raw(b"\x03\x40\x02\x40")
  }
  c.aliases = Some(homes)
  c.constants = Some(plan.nodes)
  let mut first = true
  let last = match repeat {
    Some(schedule) => schedule.vector_uses(plan, homes)
    None => None
  }
  let mut paired = -1
  for i, node in plan.nodes {
    if i == paired ||
      homes[i] == 0 ||
      (repeat is Some(schedule) && !schedule.early[i + @ir.SLOTS]) ||
      (tiled && plan.cells.contains(@ir.SLOTS + i)) ||
      (vectors is Some(v) && v.outputs.contains(@ir.SLOTS + i)) {
      continue
    }
    let id = @ir.SLOTS + i
    if last is Some(uses) &&
      i + 1 < plan.nodes.length() &&
      homes[i + 1] != 0 &&
      repeat is Some(r) &&
      r.early[id + 1] &&
      c.walk_pair(plan, uses, i) {
      paired = i + 1
      continue
    }
    match node {
      Load(_, _, width) => {
        let offset = match plan.reads[id] {
          Field(span, displacement) => {
            c.get(c.slot(@ir.SLOTS + span))
            displacement
          }
          Indexed(address) => {
            c.loop_index(plan.spans, address, width, first, snapshot, window)
            first = false
            0
          }
        }
        c.mem(loop_load(width), 0, offset)
      }
      Float4(op, a, ah, b, bh, ctrl) => {
        c.checked_float4(
          op,
          () => c.vector(a, ah),
          () => c.vector(b, bh),
          a == b && ah == bh,
          VECTOR,
        )
        c.with_index(0x0d, tiled.to_int())
        c.precision4(op, a, ah, b, bh, ctrl)
      }
      FloatEval(code, a, _, b, _, _) if private32 && @ir.sse_arithmetic(code) => {
        c.checked_arithmetic(
          code & 31,
          (code >> 11) & 7,
          a,
          b,
          FP_STATUS,
          tiled.to_int(),
        )
        c.get(FP_STATUS)
      }
      FloatEval(code, a, _, _, _, _) if private32 && @ir.sse_integer(code) => {
        c.guard_integer(a, ((code >> 5) & 7) == @fp.F32, tiled.to_int())
        c.integer_lane(code, a)
      }
      FloatEval(code, a, _, _, _, _) => {
        c.value(a)
        if ((code >> 5) & 7) == @fp.I32 {
          if exact_words is Some(limit) {
            c.raw(b"\xa7\x41")
            c.signed(1L << 24)
            c.op(0x6a)
            c.with_index(0x20, limit)
            c.op(0x4b)
            c.with_index(0x0d, tiled.to_int())
            c.value(a)
          }
          c.raw(b"\xa7\xb2")
        } else {
          c.op(0xb4)
        }
        c.float_bits(32)
      }
      _ => c.node(node, 0, id)
    }
    c.set(c.slot(homes[i]))
  }
  if vectors is Some(v) {
    c.loop_results(plan, v, homes)
  }
  if snapshot is Some(s) {
    c.loop_claim(s, !first, window)
  }
  // All input versions and physical ranges now agree. Until we
  // publish, no transfer, helper or fault can leave the commit.
  let mut pack = 0
  let mut next = 0
  for i, store in plan.stores {
    if i < next {
      continue
    }
    c.get(c.slot(@ir.SLOTS + store.span))
    if vectors is Some(v) && pack < v.packs.length() && i == v.packs[pack].first {
      c.get(VECTOR_SOURCE + pack)
      c.op(0xfd)
      c.mem(0x0b, 0, store.offset)
      pack += 1
      next = i + 4
      continue
    }
    if last is Some(_) && store.bytes == 8 && i + 1 < plan.stores.length() {
      let high = plan.stores[i + 1]
      if high.span == store.span &&
        high.offset == store.offset + 8 &&
        high.bytes == 8 {
        c.vector(store.value, high.value)
        c.op(0xfd)
        c.mem(0x0b, 0, store.offset)
        pack += 1
        next = i + 2
        continue
      }
    }
    c.value(store.value)
    c.mem(
      match store.bytes {
        1 => 0x3c
        2 => 0x3d
        4 => 0x3e
        _ => 0x37
      },
      0,
      store.offset,
    )
  }
  if window is None && snapshot is Some(s) {
    c.loop_publish(s)
  }
  if repeat is Some(schedule) && window is Some(w) {
    c.walk_exit(plan, schedule, homes, pc, w)
    return (lifted, pack)
  }
  // Push the new versions before changing *any* header parameter.
  // A source may be a guest register, another cell or the old word.
  let updates = []
  if tiled {
    for id, cell in plan.cells {
      let home = homes[id - @ir.SLOTS]
      if home != 0 && cell.next is Some(value) {
        c.value(value)
        if cell.bytes < 8 {
          c.lit(@ir.mask(cell.bytes * 8))
          c.op(0x83)
        }
        updates.push(home)
      }
    }
  }
  c.assign(plan.writes)
  for i = updates.length() - 1; i >= 0; i = i - 1 {
    c.set(c.slot(updates[i]))
  }
  c.aliases = None
  c.constants = None
  c.retire(plan.count)
  if (flags & 2) != 0 {
    let counter = c.imported_globals()
    c.with_index(0x23, counter)
    c.raw(b"\x42\x01\x7c")
    c.with_index(0x24, counter)
  }
  if window is Some(w) && snapshot is Some(s) {
    c.loop_advance(w, plan, pc)
    c.loop_publish(s)
  }
  c.raw(b"\x0c\x01\x0b")
  (lifted, pack)
}
