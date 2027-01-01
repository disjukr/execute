// SPDX-License-Identifier: MIT

///|
const T_REPEAT32 = 19

///|
const T_LOCK_PAIR = 20

///|
const T_TRACE = 2

///|
/// A tag can certify a read-only source and a writable destination.
/// A failed probe must return to the bound handler before any lock.
fn Code::t_string_page(
  c : Code,
  reg : Int32,
  ptr : Int32,
  width : Int32,
) -> Unit {
  c.t_read(reg)
  c.tee(VALUE + reg)
  c.raw(b"\xa7\xad")
  c.set(MOVE_ADDRESS)
  c.raw(b"\x02\x7e\x02\x40")
  c.indexed_guard()
  c.low_frame(T_LOW_PAGES, TARGET, 0, address=MOVE_ADDRESS)
  c.raw(b"\x0c\x01\x0b")
  c.get(FRAME)
  c.get(MOVE_ADDRESS)
  c.lit(0xfffff000UL)
  c.op(0x83)
  c.lit(if reg == 6 { 1UL } else { 2UL })
  c.op(0x84)
  c.with_index(0x10, T_PROBE)
  c.tee(TARGET)
  c.lit(4095UL)
  c.raw(b"\x83\xa7\x0d\x01")
  c.get(TARGET)
  c.op(0x0b)
  c.get(MOVE_ADDRESS)
  c.lit(4095UL)
  c.op(0x83)
  c.tee(MOVE_ADDRESS)
  c.op(0x7c)
  c.set(ptr)
  c.string_bound(width, REMAINDER)
}

///|
/// Parameters are frame, replay limit and element width (bit 3 for
/// MOVS). Return zero to execute the original bound handler. Use the
/// JIT's stream operations with the same scratch and register slots.
fn tier0_repeat32() -> Code {
  let c = Code::new(versioned=true)
  c.op(1)
  c.uint(VALUE + 8 - 3)
  c.op(0x7e)
  let src = 3
  let dst = 4
  let delta = 5
  let distance = 6
  c.raw(b"\x02\x40")
  c.with_index(0x23, T_TRACE)
  c.raw(b"\x41\x01\x71\x0d\x00")
  c.t_read(1)
  c.raw(b"\xa7\xad")
  c.tee(FIRST)
  c.raw(b"\x50\x0d\x00")
  c.get(1)
  c.bound_count()
  c.t_read(@ir.REST)
  c.lit(1024UL)
  c.op(0x83)
  c.set(REMAINDER)
  for copy in [false, true] {
    for width in [1, 2, 4] {
      c.get(2)
      c.with_index(0x41, width | (if copy { @tape.REP_COPY } else { 0 }))
      c.raw(b"\x46\x04\x40\x02\x40")
      // EDI uses ES and a MOVS source additionally needs flat DS.
      c.guard_segments(if copy { (1 << 3) | 1 } else { 1 }, fallback=true)
      if copy {
        c.t_string_page(6, src, width)
      }
      c.t_string_page(7, dst, width)
      c.string_span(
        width,
        if copy {
          [src, dst]
        } else {
          [dst]
        },
        REMAINDER,
        delta,
      )
      // No exit or service is possible until publication. Sort and
      // coalesce physical stripes even for virtual aliases.
      c.with_index(0x23, T_LEASE_TAGS)
      c.raw(b"\x45\x04\x40")
      c.get(FRAME)
      c.get(if copy { src } else { dst })
      c.get(dst)
      c.with_index(0x10, T_LOCK_PAIR)
      c.set(LOCK_HIGH)
      c.set(LOCK_LOW)
      c.op(0x0b)
      if copy {
        c.copy_stream(width, src, dst, distance, REMAINDER, 7, 8)
      } else {
        c.t_read(0)
        c.set(VALUE)
        c.get(MOVE_ADDRESS)
        c.set(TARGET)
        c.get(dst)
        c.set(MOVE_ADDRESS)
        c.fill_stream(width)
      }
      c.with_index(0x23, T_LEASE_TAGS)
      c.raw(b"\x45\x04\x40")
      c.release_pair()
      c.op(0x0b)
      let cursors = if copy { [6, 7] } else { [7] }
      for reg in cursors {
        c.get(FRAME)
        c.value(reg)
        c.get(delta)
        c.raw(b"\x7c\xa7\xad")
        c.mem(0x37, 3, reg * 8)
      }
      c.get(FRAME)
      c.t_read(1)
      c.get(FIRST)
      c.raw(b"\x7d\xa7\xad")
      c.mem(0x37, 3, 8)
      c.get(FIRST)
      c.raw(b"\x0f\x0b\x0c\x01\x0b")
    }
  }
  c.raw(b"\x0b\x42\x00\x0b")
  c
}

///|
/// Report the number of elements protected by one set of probes.
/// A miss leaves zero in the work slot for ordinary checked steps.
fn Code::t_repeat_window(c : Code, replan~ : Int32) -> Unit {
  c.get(FRAME)
  c.get(T_TARGET)
  c.t_operand(1)
  c.op(0xa7)
  c.with_index(0x10, T_REPEAT32)
  c.set(T_LEFT)
  c.get(T_CODE)
  c.get(T_LEFT)
  c.raw(b"\x37\x43\x01\x18")
  c.get(T_LEFT)
  c.raw(b"\x50\x45\x04\x40")
  c.get(FUEL)
  c.get(T_LEFT)
  c.op(0x7d)
  c.set(FUEL)
  c.t_read(1)
  c.raw(b"\x50\x04\x40")
  c.get(T_PC)
  c.t_operand(4)
  c.raw(b"\x42\x3c\x88\x7c")
  c.set(T_PC)
  // Replan the next unprocessed element or the following instruction.
  c.op(0x0b)
  c.with_index(0x0c, replan + 1)
  c.op(0x0b)
  // Reuse the plan across checked single steps. Poll the tags again
  // after a few iterations in case the first miss populated them.
  // This stream contains one bound handler and no inline accesses.
  c.get(T_PC)
  c.set(T_HEADER)
  c.get(T_TARGET)
  c.set(FIRST)
  c.lit(32UL)
  c.bound_count()
  c.get(FIRST)
  c.set(T_TRIPS)
  c.lit(1UL)
  c.set(T_LOCK)
}
