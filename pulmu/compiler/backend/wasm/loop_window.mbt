// SPDX-License-Identifier: MIT

///|
/// A window starts at an actual loop entry. With a common absolute
/// stride we can minimize remaining byte positions directly. With
/// mixed strides take the minimum number of complete iterations.
/// Both counts include the current one. The first page end or
/// possible new physical alias terminates the window.
priv struct LoopWindow {
  done : Int32
  room : Int32
  step : Int32
  trips : Bool
}

///|
fn Code::loop_window(
  c : Code,
  plan : @optimize.LoopBody,
  scratch : Int32,
) -> LoopWindow? {
  // Only invariant numerical guards can move out of the body.
  if plan.writes.any(p => plan.guards.contains(p.0)) {
    return None
  }
  let mut stride = 0
  let mut trips = false
  for span in plan.spans {
    if span.stride != 0 {
      if stride != 0 && stride != span.stride.abs() {
        trips = true
      }
      stride = span.stride.abs()
    }
  }
  guard stride > 0 else { return None }
  let done = c.slot(scratch)
  Some({ done, room: done + 1, step: if trips { 1 } else { stride }, trips, })
}

///|
fn Code::loop_room(
  c : Code,
  w : LoopWindow,
  span : @optimize.ArraySpan,
) -> Unit {
  if span.stride != 0 {
    c.range_bytes(span.high - span.low, span.stride, MOVE_ADDRESS)
    if w.trips {
      // The first element fits. Only its successors are spaced by
      // the stride. This also works for a partial stride at the end
      // and for a backwards walk starting at the first page byte.
      let stride = span.stride.abs()
      if stride > 1 {
        c.lit(1UL)
        c.op(0x7d)
        c.lit(stride.to_uint64())
        c.op(0x80)
        c.lit(1UL)
        c.op(0x7c)
      }
    }
    c.tee(TARGET)
    c.get(w.room)
    c.get(TARGET)
    c.get(w.room)
    c.raw(b"\x54\x1b")
    c.set(w.room)
  }
}

///|
/// Different strides on a single page can approach one another.
/// Keep the already verified trip. Require a fresh overlap check
/// at the next header, even when the first intervals don't touch.
fn Code::loop_convergence(
  c : Code,
  w : LoopWindow,
  a : Int32,
  b : Int32,
) -> Unit {
  c.lit(1UL)
  c.get(w.room)
  c.get(a)
  c.get(b)
  c.op(0x85)
  c.lit(4096UL)
  c.raw(b"\x54\x1b")
  c.set(w.room)
}

///|
fn Code::advance_pointers(
  c : Code,
  w : LoopWindow,
  plan : @optimize.LoopBody,
) -> Unit {
  c.get(w.room)
  c.lit(w.step.to_uint64())
  c.op(0x7d)
  c.set(w.room)
  for i, span in plan.spans {
    if span.stride != 0 {
      let ptr = c.slot(@ir.SLOTS + i)
      c.get(ptr)
      c.lit(span.stride.to_int64().reinterpret_as_uint64())
      c.op(0x7c)
      c.set(ptr)
    }
  }
}

///|
/// A successful trip has committed its entire CPU state. Repeat only
/// for the same header, deferring no poll or service. The shared path
/// publishes before consuming more than PUBLISH_INTERVAL instructions.
fn Code::loop_advance(
  c : Code,
  w : LoopWindow,
  plan : @optimize.LoopBody,
  pc : UInt64,
) -> Unit {
  c.get(w.done)
  c.lit(1UL)
  c.op(0x7c)
  c.tee(w.done)
  c.lit(@ir.PUBLISH_INTERVAL / plan.count.to_uint64())
  c.raw(b"\x5a")
  c.with_index(0x23, c.epoch_global.to_int())
  c.raw(b"\x45\x71\x0d\x00")
  c.value(@ir.PC)
  c.address(pc)
  c.raw(b"\x52\x0d\x00")
  c.get(FUEL)
  c.lit(plan.count.to_uint64())
  c.raw(b"\x54\x0d\x00")
  c.get(w.room)
  c.lit(w.step.to_uint64())
  c.raw(b"\x58\x0d\x00")
  c.advance_pointers(w, plan)
  c.raw(b"\x0c\x01\x0b\x0b")
  // A miss on trip one owns no lock. A later miss publishes the
  // committed prefix and rejoins the original budget and PC checks.
  c.get(w.done)
  c.raw(b"\x50\x0d\x00")
}
