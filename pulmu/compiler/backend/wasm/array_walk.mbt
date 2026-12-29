// SPDX-License-Identifier: MIT

///|
/// Translate the ranges of a self loop without touching guest data.
/// A miss leaves zero room and uses the ordinary move adapters, with
/// callbacks and faults in original instruction order. The local
/// limit is the minimum number of bytes left including this trip.
fn Code::open_array_walk(
  c : Code,
  walk : @optimize.ArrayWalk,
  count : Int32,
) -> Unit {
  // Drop any predecessor's stripes before either arm. The ordinary
  // adapter owns each shared access from here through the latch.
  c.publish_word()
  let tags = c.epoch_global.to_int()
  c.lit(0UL)
  c.set(RANGE_ROOM)
  c.raw(b"\x02\x40")
  c.get(FUEL)
  c.lit(count.to_uint64())
  c.raw(b"\x54\x0d\x00")
  if c.low_index() {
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
    if c.low_index() {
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
/// A section or library mapping may release the lease from inside a
/// move. A dropped lease cannot be acquired again until dispatch.
fn Code::validate_array_lease(c : Code) -> Unit {
  c.with_index(0x23, c.epoch_global.to_int())
  c.raw(b"\x45\x04\x40")
  c.lit(0UL)
  c.set(RANGE_ROOM)
  c.op(0x0b)
}

///|
/// Keep the original order, including indirect accesses, overlapping
/// mappings and SSE traps. The page proof never forwards guest data.
/// Check for revocation after a run of unproved reads, before the first
/// subsequent use of a private pointer or the next trip.
fn Code::array_trip(
  c : Code,
  walk : @optimize.ArrayWalk,
  depth : Int32,
) -> Unit {
  c.validate_array_lease()
  let batch = c.batch
  let outline = c.outline
  c.batch = false
  if walk.partial {
    c.outline = true
  }
  let mut pending = false
  for i, part in walk.parts {
    let count = part.end - part.start
    let s = part.step
    guard walk.fields[i] is Some((at, d)) else {
      c.step(s, depth, count)
      if walk.partial && s.nodes.any(n => n is Check(_, _, _, _)) {
        pending = true
      }
      continue
    }
    if pending {
      c.validate_array_lease()
      pending = false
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
      scratch
    }
    if s.single_update() {
      // A non-atomic update still needs one locked operation in
      // shared memory. Keep the original slow arm including aliases.
      c.get(RANGE_ROOM)
      c.raw(b"\x50\x04\x40")
      c.step(s, depth + 1, count)
      c.op(0x05)
      c.step(s, depth + 1, count, saved=pointer, owned=true, private_group=true)
      c.op(0x0b)
    } else {
      c.step(s, depth, count, array_pointer=pointer)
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
  c.get(RANGE_ROOM)
  c.lit(walk.distance.to_uint64())
  c.op(0x7d)
  c.lit(0UL)
  c.get(RANGE_ROOM)
  c.lit(walk.distance.to_uint64())
  c.raw(b"\x56\x1b")
  c.set(RANGE_ROOM)
}
