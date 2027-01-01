// SPDX-License-Identifier: MIT

///|
/// Translate the ranges of a self loop without touching guest data.
/// A miss leaves zero room for direct accesses. The local limit
/// is the minimum number of bytes left including this trip.
fn Code::open_array_walk(
  c : Code,
  walk : @optimize.ArrayWalk,
  count : Int32,
) -> Unit {
  // Drop any predecessor's stripes before either arm. Each shared
  // access now acquires its own stripe or validates a generation.
  c.publish_word()
  let tags = c.epoch_global.to_int()
  c.lit(0UL)
  c.set(RANGE_ROOM)
  c.raw(b"\x02\x40")
  c.get(FUEL)
  c.lit(count.to_uint64())
  c.raw(b"\x54\x0d\x00")
  if walk.partial {
    c.lit(0UL)
    c.set(c.array_cache(walk))
  } else if c.low_index() {
    c.indexed_guard()
  } else {
    c.with_index(0x23, tags)
    c.raw(b"\x45\x0d\x00")
  }
  let mut moving = false
  for span in walk.spans {
    let width = span.high - span.low
    c.lit(span.low.to_int64().reinterpret_as_uint64())
    for (reg, scale) in span.terms {
      c.value(reg)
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
    if walk.partial {
      c.array_probe(width, span.rights, c.slot(span.pointer) + 1)
    } else if c.low_index() {
      c.indexed_pointer(width, TARGET)
    } else {
      c.range_pointer(width, span.rights)
    }
    c.set(c.slot(span.pointer))
    if span.stride != 0 {
      c.range_bytes(width, span.stride, MOVE_ADDRESS)
      if moving {
        c.tee(TARGET)
        c.get(RANGE_ADDRESS)
        c.get(TARGET)
        c.get(RANGE_ADDRESS)
        c.raw(b"\x54\x1b")
      }
      c.set(RANGE_ADDRESS)
      moving = true
    }
  }
  c.get(RANGE_ADDRESS)
  c.set(RANGE_ROOM)
  c.op(0x0b)
}

///|
/// Resolve metadata only, with the same frame tag and permission mask
/// used by the scalar adapter. The mapping reader pins the translation.
/// It does not grant exclusive data access. A miss must invalidate the
/// active prefix before the page service is allowed to run.
fn Code::array_probe(
  c : Code,
  width : Int32,
  rights : Int32,
  word : Int32,
  cache~ : Int32 = -1,
  fail~ : Int32 = 0,
  resident~ : Bool = false,
  literal~ : Bool = false,
) -> Unit {
  if width > 1 {
    c.get(MOVE_ADDRESS)
    c.lit(4095UL)
    c.op(0x83)
    c.lit((4096 - width).to_uint64())
    c.op(0x56)
    c.trip_abort(TRIP_SPLIT, fail)
  }
  let frame = if cache < 0 { TARGET } else { cache + 1 }
  fn page_tag() -> Unit {
    c.get(MOVE_ADDRESS)
    c.lit(0xfffffffffffff000UL)
    c.op(0x83)
    c.lit(rights.to_uint64())
    c.op(0x84)
  }
  // A cached span needs the tag even on a resident hit. An uncached
  // PE32 span can defer it to the cold permission probe.
  let direct = resident && cache < 0
  if direct {
    c.raw(b"\x02\x7e")
  } else {
    page_tag()
  }
  if cache >= 0 {
    // A nonzero read tag uniquely identifies the full virtual page.
    // Check the current offset even on hits, including the final byte.
    c.tee(TARGET)
    c.get(cache)
    c.raw(b"\x52\x04\x40")
    c.get(TARGET)
    c.set(cache)
  } else if !direct {
    c.set(TARGET)
  }
  if resident {
    // The process mapping reader protects a nonzero RW translation.
    // An absent table or a zero entry can still be a legal image,
    // section, read-only or watched page. Try its permission tag.
    // A cache miss may still need the original tag in TARGET.
    let table = c.epoch_global.to_int() + 1
    c.raw(b"\x02\x7e\x02\x40")
    c.with_index(0x23, table)
    c.raw(b"\x50\x0d\x00")
    c.low_frame(table, word, 0, address=MOVE_ADDRESS)
    if direct {
      // A nonzero index entry names an aligned private RW frame. Only
      // a live exclusive lease may skip computing its stripe. The
      // speculative leaf cannot enter the page service or release the
      // lease before validation and publication.
      c.with_index(0x23, c.epoch_global.to_int())
      c.raw(b"\x0d\x02")
    }
    c.raw(b"\x0c\x01\x0b")
    // An absolute read often names an image constant, absent from
    // the RW index. Only the exclusive reader can use a tagged hit
    // without a stripe. A miss must still reach the normal probe.
    if direct && literal && rights == 1 {
      let tags = c.epoch_global.to_int()
      c.raw(b"\x02\x40")
      c.with_index(0x23, tags)
      c.raw(b"\x45\x0d\x00")
      c.cached_read_frame(TARGET, tags, 0)
      c.raw(b"\x0c\x02\x0b")
    }
    if direct {
      page_tag()
      c.set(TARGET)
    }
    // The engine's probe_page reads only the current lease tags and
    // private counters. It cannot fault in a page or wait for a writer.
    // A miss still leaves the trip before the precise page service.
  }
  c.get(FRAME)
  c.get(TARGET)
  c.op(0x10)
  c.probe_calls.push(c.bytes.length())
  c.op(0)
  if resident {
    c.op(0x0b)
  }
  c.tee(frame)
  c.lit(4095UL)
  c.raw(b"\x83\x50\x45")
  c.trip_abort(TRIP_MAPPING, fail + (direct || cache >= 0).to_int())
  c.stripe(FRAME, frame)
  c.set(word)
  if cache >= 0 {
    c.op(0x0b)
  }
  c.get(frame)
  if direct {
    c.op(0x0b)
  }
  c.get(MOVE_ADDRESS)
  c.lit(4095UL)
  c.raw(b"\x83\x7c")
}

///|
/// A private pointer can bypass synchronization. A shared pointer must
/// still sample a stable generation and retry under the same lock as
/// the ordinary adapter. No value crosses a guest store.
fn Code::array_read(
  c : Code,
  a : Int32,
  bytes : Int32,
  ptr : Int32,
  source : Int32,
  cache : Int32,
  depth : Int32,
) -> Unit {
  c.raw(b"\x02\x40\x02\x40")
  c.get(RANGE_ROOM)
  c.raw(b"\x50\x0d\x00")
  if source < 0 {
    // Compute an input-dependent address only at its original read.
    c.value(a)
    c.set(MOVE_ADDRESS)
    c.array_probe(bytes, 1, cache + 2, cache~)
  } else {
    c.get(c.slot(source))
  }
  c.set(c.slot(ptr))
  c.with_index(0x23, c.epoch_global.to_int())
  c.raw(b"\x45\x04\x7e")
  c.get(if source < 0 { cache + 2 } else { c.slot(source) + 1 })
  c.set(c.slot(ptr) + 1)
  c.sample_load(ptr, 0, bytes, single=true)
  c.op(0x05)
  c.scalar_load(ptr, 0, bytes)
  c.op(0x0b)
  c.set(c.slot(ptr + 1))
  c.raw(b"\x0c\x01\x0b")
  if source < 0 {
    // No address survives the first call that may change mappings.
    c.lit(0UL)
    c.set(RANGE_ROOM)
  }
  c.move_call(a, bytes, None, ptr + 1, depth + 1, retry_lease=false)
  c.op(0x0b)
}

///|
fn Code::array_lock(c : Code, pointer : Int32) -> Unit {
  c.with_index(0x23, c.epoch_global.to_int())
  c.raw(b"\x45\x04\x40")
  if c.batch {
    c.acquire(pointer)
  } else {
    c.spin(c.slot(pointer) + 1)
  }
  c.op(0x0b)
}

///|
fn Code::array_unlock(c : Code, pointer : Int32) -> Unit {
  // In a batched loop the ordinary publication points also cover
  // this word, including the fallthrough to an unrelated adapter.
  if c.batch {
    return
  }
  // Nothing in a certified store or update can enter a service, call
  // a memory adapter, trap or change the lease while holding the word.
  c.with_index(0x23, c.epoch_global.to_int())
  c.raw(b"\x45\x04\x40")
  c.unlock(c.slot(pointer) + 1)
  c.op(0x0b)
}

///|
/// Keep one scratch pointer for a displaced field. A separate tag,
/// host page and physical stripe follow the last indexed read page.
fn Code::array_cache(c : Code, walk : @optimize.ArrayWalk) -> Int32 {
  c.slot(walk.spans[0].pointer + walk.spans.length() + 1)
}

///|
/// -1 requests a metadata-only probe at the next actual trip. Zero
/// keeps the scalar path. Positive counts are byte positions certified
/// for every range. A cold tag, split element or callback gets one
/// retry after scalar execution can populate the cache. Do not probe
/// at an exit or pre-fault the first byte of a later iteration.
fn Code::start_array_walk(
  c : Code,
  walk : @optimize.ArrayWalk,
  count : Int32,
) -> Unit {
  if walk.partial {
    c.lit(0xffffffffffffffffUL)
    c.set(RANGE_ROOM)
    c.lit(1UL)
    c.set(c.array_cache(walk) + 3)
  } else {
    c.open_array_walk(walk, count)
  }
}

///|
fn Code::renew_array_walk(
  c : Code,
  walk : @optimize.ArrayWalk,
  count : Int32,
) -> Unit {
  if walk.partial {
    c.get(RANGE_ROOM)
    c.raw(b"\x42\x00\x53\x04\x40")
    c.open_array_walk(walk, count)
    c.op(0x0b)
  }
}

///|
/// No write moves across any access. A failed translation or a split
/// sends the rest of this trip to the scalar adapters.
fn Code::array_trip(
  c : Code,
  walk : @optimize.ArrayWalk,
  depth : Int32,
) -> Unit {
  let cache = if walk.partial {
    c.array_cache(walk)
  } else {
    c.with_index(0x23, c.epoch_global.to_int())
    c.raw(b"\x45\x04\x40")
    c.lit(0UL)
    c.set(RANGE_ROOM)
    c.op(0x0b)
    -1
  }
  let batch = c.batch
  let outline = c.outline
  // Only the compact mapping path uses the same per-operand
  // stripe layout. Slow adapters publish before entering a service.
  c.batch = walk.partial && batch && c.short_access
  if walk.partial {
    c.outline = true
  }
  for i, part in walk.parts {
    let count = part.end - part.start
    let s = part.step
    guard walk.fields[i] is Some((at, d)) else {
      c.step(s, depth, count, array_cache=cache)
      continue
    }
    let span = walk.spans[at]
    let pointer = if d == span.low {
      span.pointer
    } else {
      // Only one live pointer per span, even for an unrolled loop.
      let scratch = walk.spans[0].pointer + walk.spans.length()
      c.get(c.slot(span.pointer))
      c.lit((d - span.low).to_uint64())
      c.op(0x7c)
      c.set(c.slot(scratch))
      if walk.partial {
        c.get(c.slot(span.pointer) + 1)
        c.set(c.slot(scratch) + 1)
      }
      scratch
    }
    if s.single_update() {
      // A non-atomic update still needs one locked operation in
      // shared memory. Keep the original slow arm including aliases.
      c.get(RANGE_ROOM)
      c.raw(b"\x50\x04\x40")
      c.step(s, depth + 1, count)
      c.op(0x05)
      if walk.partial {
        c.array_lock(pointer)
      }
      c.step(
        s,
        depth + 1,
        count,
        saved=pointer,
        owned=true,
        private_group=true,
        single=Some([s.stores[0].address]),
      )
      if walk.partial {
        c.array_unlock(pointer)
      }
      c.op(0x0b)
    } else {
      c.step(
        s,
        depth,
        count,
        array_pointer=pointer,
        array_cache=cache,
        single=if s.stores is [word] { Some([word.address]) } else { None },
      )
    }
  }
  c.outline = outline
  c.batch = batch
  // A pointer may move beyond the page only after its last use.
  // Zero room prevents dereferencing it on the next backedge.
  for span in walk.spans {
    if span.stride != 0 {
      c.get(c.slot(span.pointer))
      c.lit(span.stride.to_int64().reinterpret_as_uint64())
      c.op(0x7c)
      c.set(c.slot(span.pointer))
    }
  }
  if walk.partial {
    c.get(RANGE_ROOM)
    c.lit(walk.distance.to_uint64())
    c.raw(b"\x56\x04\x7e")
    c.get(RANGE_ROOM)
    c.lit(walk.distance.to_uint64())
    c.raw(b"\x7d\x05")
    // Exhaustion of a proven range gives the next page one retry
    // even if the previous one itself needed a warmup trip.
    c.get(RANGE_ROOM)
    c.get(cache + 3)
    c.raw(b"\x84\x50\x04\x7e\x42\x00\x05")
    c.get(RANGE_ROOM)
    c.set(cache + 3)
    c.raw(b"\x42\x7f\x0b\x0b")
    c.set(RANGE_ROOM)
    return
  }
  c.get(RANGE_ROOM)
  c.lit(walk.distance.to_uint64())
  c.op(0x7d)
  c.lit(0UL)
  c.get(RANGE_ROOM)
  c.lit(walk.distance.to_uint64())
  c.raw(b"\x56\x1b")
  c.set(RANGE_ROOM)
}
