// SPDX-License-Identifier: MIT

///|
/// Translate the ranges of a self loop without touching guest data.
/// A miss leaves zero room and goes through the original block, where
/// page callbacks and faults occur in instruction order. The local
/// limit is the minimum number of bytes left including this trip.
fn Code::open_array_walk(
  c : Code,
  walk : @optimize.ArrayWalk,
  count : Int32,
) -> Unit {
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
    c.set(TARGET)
    for (id, offset) in span.pointers {
      c.get(TARGET)
      if offset != span.low {
        c.lit((offset - span.low).to_uint64())
        c.op(0x7c)
      }
      c.set(c.slot(id))
    }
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
  c.publish_word()
  c.get(RANGE_ADDRESS)
  c.set(RANGE_ROOM)
  c.op(0x0b)
}

///|
/// Reuse the loop's normal backedge, epoch, budget and transfer
/// counters. Each instruction retains its original width and PC,
/// including a trap between a successful store and a later read.
fn Code::array_trip(
  c : Code,
  walk : @optimize.ArrayWalk,
  steps : Array[@ir.Step],
  depth : Int32,
) -> Unit {
  c.get(RANGE_ROOM)
  c.op(0x50)
  c.with_index(0x23, c.epoch_global.to_int())
  c.raw(b"\x45\x72\x45\x04\x40")
  for i, step in steps {
    c.step(step, depth + 1, 1, saved=walk.starts[i], private_group=true)
  }
  // A pointer may move beyond the page only after its last use.
  // Zero room prevents dereferencing it on the next backedge.
  for span in walk.spans {
    if span.stride != 0 {
      for (id, _) in span.pointers {
        c.get(c.slot(id))
        c.lit(span.stride.to_int64().reinterpret_as_uint64())
        c.op(0x7c)
        c.set(c.slot(id))
      }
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
  c.op(0x05)
  c.lit(0UL)
  c.set(RANGE_ROOM)
}
