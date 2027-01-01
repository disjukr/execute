// SPDX-License-Identifier: MIT

///|
/// A nonzero trip budget replays either one bound REP handler or
/// inline accesses to a validated mapping with an aligned stripe.
/// No host calls or unchecked exits are allowed with the stripe live.
const T_TRIPS = 27

///|
const T_PAGE = 28

///|
const T_DELTA = 29

///|
const T_LOCK = 30

///|
const T_STAMP = 31

///|
const T_HEADER = 32

///|
const T_BEFORE = 33

///|
const T_PROBE = 17

///|
/// Skip the four-word batch header on entry and on every back edge.
fn Code::t_skip_header(c : Code) -> Unit {
  c.get(T_CODE)
  c.raw(b"\x41\x20\x6a")
  c.set(T_CURSOR)
}

///|
fn Code::t_begin_loop(c : Code) -> Unit {
  // A plain stream has exactly three words per instruction. A
  // repeatable one carries four extra words before the first triple.
  c.get(T_LIMIT)
  c.raw(b"\x41\x03\x70\x04\x40")
  c.t_operand(0)
  c.set(T_WORD)
  c.t_operand(3)
  c.set(T_TARGET)
  // A zero first word with a REP descriptor in word 1 requests a
  // standalone stream. With both zero, charge the register-only trips
  // already folded into the frame before executing the final trip.
  c.get(T_WORD)
  c.raw(b"\x50\x04\x40")
  c.t_operand(1)
  c.raw(b"\x50\x04\x40")
  c.get(FUEL)
  c.get(T_TARGET)
  c.op(0x7d)
  c.set(FUEL)
  c.op(0x05)
  c.t_repeat_window(replan=3)
  c.op(0x0b)
  c.op(0x05)
  c.t_record_work(false)
  c.raw(b"\x02\x40")
  c.t_address()
  c.get(T_ADDR)
  c.lit(4095UL)
  c.op(0x83)
  c.t_operand(2)
  c.raw(b"\x56\x0d\x00")
  c.get(FRAME)
  c.get(T_ADDR)
  c.lit(0xfffffffffffff000UL)
  c.op(0x83)
  c.tee(T_PAGE)
  c.t_word(0, 3UL)
  c.op(0x84)
  c.with_index(0x10, T_PROBE)
  c.tee(T_DELTA)
  c.lit(4095UL)
  c.raw(b"\x83\xa7\x0d\x00")
  c.stripe(FRAME, T_DELTA)
  c.set(T_LOCK)
  c.get(T_DELTA)
  c.get(T_PAGE)
  c.op(0x7d)
  c.set(T_DELTA)
  c.get(T_PC)
  c.set(T_HEADER)
  c.get(FUEL)
  c.set(T_BEFORE)
  c.get(T_TARGET)
  c.set(T_TRIPS)
  c.spin(T_LOCK, stamp=T_STAMP)
  c.raw(b"\x0b\x0b")
  c.t_skip_header()
  c.op(0x0b)
}

///|
fn Code::t_release(c : Code) -> Unit {
  // An odd lock denotes the unmodified REP handler. It acquired
  // and published its own operands at every instruction boundary.
  c.get(T_LOCK)
  c.raw(b"\xa7\x41\x01\x71\x45\x04\x40")
  c.unlock(T_LOCK, scratch=T_STAMP, stamp=T_STAMP)
  c.t_record_work(true)
  c.op(0x0b)
  c.lit(0UL)
  c.set(T_TRIPS)
}

///|
fn Code::t_record_work(c : Code, completed : Bool) -> Unit {
  c.get(T_CODE)
  if completed {
    c.get(T_BEFORE)
    c.get(FUEL)
    c.op(0x7d)
  } else {
    c.lit(0UL)
  }
  c.raw(b"\x37\x43\x01\x18")
}

///|
fn Code::t_continue(c : Code) -> Unit {
  c.get(T_TRIPS)
  c.raw(b"\x50\x45\x04\x40")
  c.get(T_PC)
  c.get(T_HEADER)
  c.op(0x51)
  c.get(T_TRIPS)
  c.raw(b"\x42\x01\x56\x71\x04\x40")
  c.get(T_TRIPS)
  c.raw(b"\x42\x01\x7d")
  c.set(T_TRIPS)
  c.t_skip_header()
  c.raw(b"\x0c\x02\x0b")
  c.t_release()
  c.op(0x0b)
}

///|
/// Check the actual address on every access. This also handles lists
/// that replace their own base with the first load. Publish before an
/// operand outside the leased page and use normal fault semantics.
fn Code::t_leased_access(c : Code, write : Bool) -> Unit {
  c.get(T_TRIPS)
  c.raw(b"\x50\x45\x04\x40")
  c.get(T_ADDR)
  c.get(T_PAGE)
  c.op(0x7d)
  c.lit(4096UL)
  c.t_word(24, 255UL)
  c.raw(b"\x7d\x58\x04\x40")
  c.get(T_ADDR)
  c.get(T_DELTA)
  c.op(0x7c)
  c.set(T_ADDR)
  for i in [3, 2, 0, 1] {
    if i != 1 {
      c.t_word(24, 255UL)
      c.lit(1UL << i)
      c.raw(b"\x51\x04\x40")
    }
    c.get(T_ADDR)
    if write {
      c.get(T_DATA)
      c.mem([0x3c, 0x3d, 0x3e, 0x37][i], 0, 0)
    } else {
      c.mem([0x31, 0x33, 0x35, 0x29][i], 0, 0)
      c.set(T_DATA)
    }
    if i != 1 {
      c.op(0x05)
    }
  }
  c.raw(b"\x0b\x0b\x0b\x0c\x02\x0b")
  c.t_release()
  c.op(0x0b)
}
