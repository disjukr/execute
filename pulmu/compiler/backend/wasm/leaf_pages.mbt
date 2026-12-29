// SPDX-License-Identifier: MIT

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
  if resident &&
    c.low_index() &&
    span.narrow &&
    (span.rights == 1 || span.rights == 3) {
    // MOVE_ADDRESS has already wrapped at 32 bits. This route
    // also computes the stripe when the reader isn't exclusive.
    c.array_probe(width, span.rights, word, cache~, fail~, resident=true)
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
/// Alias checks use the actual first byte even when a read offset
/// has been folded into its Wasm memory instruction.
fn Code::span_start(
  c : Code,
  ptr : Int32,
  definitions : (@optimize.FloatLeaf, FixedArray[Bool])?,
  i : Int32,
) -> Unit {
  c.get(ptr)
  if definitions is Some((plan, _)) {
    let low = match plan.written {
      Some((index, bias, _)) if index == i => bias
      _ => 0
    }
    let bias = low + plan.field_bias(i)
    if bias != 0 {
      c.lit(bias.to_uint64())
      c.op(0x7c)
    }
  }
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
