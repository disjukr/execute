// SPDX-License-Identifier: MIT

///|
/// Restrict the extra probes to moving, read-only field groups
/// larger than a scalar. Each has an independent interval cache.
fn crossing_reads(plan : @optimize.FloatLeaf) -> UInt64 {
  let mut mask = 0UL
  for i, p in plan.pages {
    let s = plan.spans[i]
    if p is None && interval_reader(plan, i) && s.high - s.low > 8 {
      mask = mask | (1UL << i)
    }
  }
  mask
}

///|
/// Probe both ends of a split PE32 interval. It is at most one
/// page wide. Only consecutive physical frames permit a single host
/// pointer and the ordinary full-width disjointness check. The
/// interval cache still admits just starts inside the first page,
/// so every split takes this path even after a successful read.
fn Code::span_pair(
  c : Code,
  width : Int32,
  pointer : Int32,
  i : Int32,
  s : LoopSnapshot,
  fail : Int32,
) -> Unit {
  let spare = s.words.length() - 1
  c.array_probe(1, 1, s.words[i].0, fail~, resident=true)
  c.tee(pointer)
  c.get(MOVE_ADDRESS)
  c.lit(4095UL)
  c.op(0x83)
  c.lit((4096 - width).to_uint64())
  c.raw(b"\x56\x04\x40")
  // A second distinct crossing in the same trip needs another
  // generation. Never replace one that is still awaiting validation.
  c.get(s.words[spare].0)
  c.get(s.words[s.writers[0]].0)
  c.op(0x52)
  if s.active >= 0 {
    c.raw(b"\x04\x40")
    // Retry only after progress. If this very trip needs two
    // crossings, no fresh group can make more space for them.
    c.get(s.active)
    c.op(0x50)
    c.trip_abort(TRIP_SPLIT, fail + 2)
    c.retry_batch(s, fail + 2)
    c.op(0x0b)
  } else {
    c.trip_abort(TRIP_SPLIT, fail + 1)
  }
  c.get(MOVE_ADDRESS)
  c.get(MOVE_ADDRESS)
  c.lit((width - 1).to_uint64())
  c.op(0x7c)
  c.tee(MOVE_ADDRESS)
  c.lit(0xffffffffUL)
  c.op(0x56)
  c.trip_abort(TRIP_SPLIT, fail + 1)
  // On a page miss leaf_displace invalidated the local translation
  // delta. Stage the new stripe there until both probes and the first
  // sample succeed. A failed probe can still commit an earlier prefix.
  let temp = if s.active >= 0 {
    s.pages + 2 * spare + i
  } else {
    s.words[spare].0
  }
  c.array_probe(1, 1, temp, fail=fail + 1, resident=true)
  c.get(pointer)
  c.lit((width - 1).to_uint64())
  c.raw(b"\x7c\x52")
  c.trip_abort(TRIP_SPLIT, fail + 1)
  c.set(MOVE_ADDRESS)
  if s.active >= 0 {
    let words = s.words.copy()
    words[spare] = (temp, s.words[spare].1)
    c.loop_sample({ ..s, words, }, spare, spare + 1, fail=fail + 1)
    // An exclusive reader does not consume a generation slot.
    c.get(s.words[s.writers[0]].0)
    c.get(temp)
    c.with_index(0x23, c.epoch_global.to_int())
    c.op(0x1b)
    c.set(s.words[spare].0)
  } else {
    c.loop_sample(s, spare, spare + 1, fail=fail + 1)
  }
  c.op(0x0b)
}

///|
/// A lease can use the low index directly. On a miss try the checked
/// tag for the current rights, including read-only mappings.
fn Code::span_probe(
  c : Code,
  span : @optimize.ArraySpan,
  word : Int32,
  fail : Int32,
  cache~ : Int32 = -1,
  resident~ : Bool = false,
) -> Unit {
  let width = span.high - span.low
  if resident && c.low_index() && span.narrow && span.rights is (1 | 2 | 3) {
    // MOVE_ADDRESS has already wrapped at 32 bits. This route
    // also computes the stripe when the reader isn't exclusive.
    // A resident RW page covers a write-only output buffer. On a
    // miss the permission tag must still include the write bit.
    c.array_probe(
      width,
      span.rights,
      word,
      cache~,
      fail~,
      resident=true,
      literal=span.terms.is_empty(),
    )
  } else if c.low_index() && span.narrow {
    c.raw(b"\x02\x7e\x02\x40")
    c.indexed_span(width, TARGET)
    c.raw(b"\x0c\x01\x0b")
    c.array_probe(width, span.rights, word, cache~, fail=1 + fail)
    c.op(0x0b)
  } else {
    c.array_probe(width, span.rights, word, cache~, fail~)
  }
}

///|
/// Within a speculative leaf the mapping reader stays pinned until
/// commitment or bailout. The only slow operation here is a metadata
/// probe. No page service, reentry or release can intervene. The
/// bounds and data stamps are rebuilt on each backedge. A cached
/// frame is valid only for the same tag within the pinned reader.
fn Code::span_reuse(
  c : Code,
  plan : @optimize.FloatLeaf,
  lease : @optimize.LeafPage,
  snapshot : LoopSnapshot,
  i : Int32,
  fail : Int32,
) -> Unit {
  let span = plan.spans[i]
  let old = plan.spans[lease.source]
  let old_ptr = c.slot(@ir.SLOTS + lease.source)
  let word = snapshot.words[i].0
  if lease.same_base {
    // Compare PE32 base values, not the first loaded values. The
    // displacement must fit in the original physical page even when
    // adding it to the base would wrap the virtual address.
    c.value(old.pointer)
    c.op(0xa7)
    c.value(span.pointer)
    c.raw(b"\xa7\x46")
    c.get(old_ptr)
    c.lit(4095UL)
    c.op(0x83)
    c.lit((4096 - (span.high - old.low)).to_uint64())
    c.raw(b"\x58\x71")
  } else {
    // For a pointer loaded through SP the actual offset is dynamic.
    // An unsigned subtraction rejects either a different page or a
    // split. Mask the virtual page *after* the PE32 addition.
    c.get(MOVE_ADDRESS)
    c.value(old.pointer)
    c.lit(old.low.to_int64().reinterpret_as_uint64())
    c.op(0x7c)
    c.lit(0xfffff000UL)
    c.raw(b"\x83\x7d")
    c.lit((4096 - (span.high - span.low)).to_uint64())
    c.op(0x58)
  }
  c.raw(b"\x04\x7e")
  // The stripe identity follows the physical frame. The snapshot
  // decides whether the earlier sample covers the second pointer.
  c.get(snapshot.words[lease.source].0)
  c.set(word)
  c.get(old_ptr)
  if lease.bias == 0 {
    c.lit(0xfffffffffffff000UL)
    c.op(0x83)
    c.get(MOVE_ADDRESS)
    c.lit(4095UL)
    c.raw(b"\x83\x7c")
  }
  c.op(0x05)
  c.span_probe(span, word, fail + 1, resident=plan.resident_pages)
  if lease.bias != 0 {
    // The same memory instruction handles misses. Subtract the
    // folded offset only after validating the real effective address.
    // Wasm effective addresses must never rely on unsigned wrap.
    c.tee(TARGET)
    c.lit(lease.bias.to_uint64())
    c.op(0x54)
    c.trip_abort(TRIP_SPLIT, fail + 1)
    c.get(TARGET)
    c.lit(lease.bias.to_uint64())
    c.op(0x7d)
  }
  c.op(0x0b)
}

///|
fn interval_reader(plan : @optimize.FloatLeaf, i : Int32) -> Bool {
  plan.range_writer >= 0 &&
  (plan.pinned_spans & (1UL << i)) == 0UL &&
  plan.spans[i].rights == 1 &&
  plan.spans[i].narrow &&
  plan.field_bias(i) == 0
}

///|
/// Cached bounds are on *guest starts*, after PE32 wrapping. A hit
/// proves containment and disjointness, not stability of the data.
/// The mapping reader, physical stripe and page remain live only
/// inside this loop. Rebuild the pointer at the new page offset.
fn Code::span_hit(
  c : Code,
  cache : Int32,
  pointer : Int32,
  bias : Int32,
) -> Unit {
  c.get(MOVE_ADDRESS)
  c.get(cache)
  c.op(0x7d)
  c.get(cache + 1)
  c.raw(b"\x58\x04\x40")
  if bias >= 0 {
    c.get(MOVE_ADDRESS)
    c.get(bias)
    c.op(0x7c)
  } else {
    c.get(pointer)
    c.lit(0xfffffffffffff000UL)
    c.op(0x83)
    c.get(MOVE_ADDRESS)
    c.lit(4095UL)
    c.raw(b"\x83\x84")
  }
  c.set(pointer)
  c.op(0x05)
}

///|
/// The full translation, width and alias checks have succeeded.
/// Restrict the next starting address to the same physical page,
/// on the same side of the invariant writer if the pages coincide.
/// Keep the lower bound and maximum unsigned distance in the two
/// locals normally reserved for this span's translation tag and page.
fn Code::span_interval(
  c : Code,
  cache : Int32,
  pointer : Int32,
  width : Int32,
  leaf : (@optimize.FloatLeaf, FixedArray[Bool]),
) -> Unit {
  c.span_bounds(cache, pointer, width, leaf)
  c.op(0x0b)
}

///|
fn Code::span_bounds(
  c : Code,
  cache : Int32,
  pointer : Int32,
  width : Int32,
  leaf : (@optimize.FloatLeaf, FixedArray[Bool]),
) -> Unit {
  let (plan, _) = leaf
  let definitions = Some(leaf)
  let writer = plan.range_writer
  let other = c.slot(@ir.SLOTS + writer)
  let span = plan.spans[writer]
  c.get(MOVE_ADDRESS)
  c.lit(0xfffff000UL)
  c.op(0x83)
  c.set(cache)
  c.lit((4096 - width).to_uint64())
  c.set(cache + 1)
  c.get(other)
  let bias = span_bias(definitions, writer)
  if bias != 0UL {
    c.lit(bias)
    c.op(0x7c)
  }
  c.tee(TARGET)
  c.get(pointer)
  c.op(0x85)
  c.lit(4096UL)
  c.raw(b"\x54\x04\x40")
  c.get(pointer)
  c.get(TARGET)
  c.raw(b"\x54\x04\x40")
  // Below the first written byte. The last legal read ends there.
  c.get(TARGET)
  c.lit(4095UL)
  c.op(0x83)
  c.lit(width.to_uint64())
  c.op(0x7d)
  c.set(cache + 1)
  c.op(0x05)
  // Above the last written byte. Exclude the entire written prefix.
  c.get(TARGET)
  c.lit(4095UL)
  c.op(0x83)
  c.lit(overlap_length(definitions, writer, span.high - span.low))
  c.op(0x7c)
  c.tee(TARGET)
  c.get(cache)
  c.op(0x7c)
  c.set(cache)
  c.get(cache + 1)
  c.get(TARGET)
  c.op(0x7d)
  c.set(cache + 1)
  c.raw(b"\x0b\x0b")
}

///|
/// Alias checks use the actual first byte even when a read offset
/// has been folded into its Wasm memory instruction.
fn span_bias(
  definitions : (@optimize.FloatLeaf, FixedArray[Bool])?,
  i : Int32,
) -> UInt64 {
  guard definitions is Some((plan, _)) else { return 0UL }
  let low = match plan.written {
    Some((index, bias, _)) if index == i => bias
    _ => 0
  }
  (low + plan.field_bias(i)).to_uint64()
}

///|
fn overlap_length(
  definitions : (@optimize.FloatLeaf, FixedArray[Bool])?,
  i : Int32,
  width : Int32,
) -> UInt64 {
  if definitions is Some(({ written: Some((writer, _, size)), .. }, _)) &&
    i == writer {
    size.to_uint64()
  } else {
    width.to_uint64()
  }
}
